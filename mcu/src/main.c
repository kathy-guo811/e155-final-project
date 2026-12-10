/*
File: main.c
Authors: Ishita Raje (MAX30102 test), Kathy Guo (FPGA link test, 1E)
Date: 11/16/2026 (calibration pin added 11/28/2026,
      UART output and PPG beat detection 2A/2B added 11/29/2026,
      session state machine 4B and response score 4C added 12/5/2026,
      2 min questioning in 6 question slots and results bars added 12/8/2026)

Bring-up tests for both MCU data paths, run together in one 10 ms loop.

  RUN_PPG: MAX30102 over I2C on PA9/PA10.
    No sensor: prints "No ACK from MAX30102" and keeps running the FPGA test.
    Sensor:    prints PART_ID (expect 0x15), then streams
               P,red,ir
    PPG_PROCESS = 1 runs beat detection (PPG_PROC.c) on IR and prints a line
    per heartbeat:
               B,peak_index,ibi_ms,hr_bpm_x10,rmssd_ms_x10,age
    plus "# finger on" / "# finger off".
    PPG_SYNTHETIC = 1 replaces the sensor with a stored 60 s synthetic PPG
    (PPG_SYNTH.h, known beat intervals) fed at 100 Hz, for the 2B
    "synthetic PPG with known intervals" check. No sensor needed.

  Output: PRINT_TO_UART = 1 sends printf to USART2 = the ST-LINK virtual COM
    port, 115200 8N1. Live plot:  python3 mcu/script/ppg_plot.py PORT
    PRINT_TO_UART = 0 goes back to the SEGGER debug terminal.

  RUN_FPGA: reads the 16-byte GSR frame from the FPGA every 10 ms
    (FPGA_FRAME.c/.h). Prints one line per new GSR sample:
               G,seq,raw,filtered,baseline,delta,status,scr_count,scr_amp
    and every 100 frames (1 s) a stats line starting with "#".
    COUNTER_TEST = 1 checks every field against the pattern sent by
    fpga/src/top_1e_link.sv.
    1E passes when hdr_err, csum_err, seq_gaps and pattern_err stay 0 for 5 min.

  Session (4B, SESSION.c): two active-low buttons with internal pull-ups.
    IDLE --Start--> CALIBRATE 30 s --> QUESTION 2 min --> DONE --Start--> ...
    QUESTION is 6 slots of 20 s. The status shows "Question N · s" so the
    questioner knows when to ask; question 1 is a warm-up. Prints
      # Q,N        when question N starts
      # RESULT Q1=+22% Q2=+6% ... biggest=Q4    at the end
      # AVERAGES hr_change=+6 gsr_delta_avg=+250
    and the screen shows one bar per question (GSR response in percent), with
    the HR and GSR columns switched to those two averages.
    Reset from any state goes back to IDLE and clears the baselines.
    AUTO_START = 1 presses Start once at boot (bench testing without buttons).
    CAL_PIN drives the FPGA's mcu_cal input: high only during CALIBRATE
    (the FPGA averages the resting GSR into its baseline, SCR detection off).
    Each new calibration replaces the FPGA baseline. Prints
      # CAL START / # CAL END / # BASELINE ... / # QUESTION START / # RESET
    and during questioning one line per second:
      S,second,score,hr_bpm_x10,gsr_delta,scr_events,hr%,hrv%,gsr%,scr%
    (each % is that part of the score, 0..100, or -1 if left out), then
      # SESSION DONE mean_score=.. peak_score=.. scr_events=.. ...

  Response score (4C, SCORE.c): 0..100 from heart-rate rise, HRV drop,
    GSR delta and SCR events, each relative to this person's calibration.
    Shown on the score bar during questioning and frozen when DONE.

  RUN_TFT: uses the ILI9488 TFT (SPI3, ILI9488.c/.h).
    TFT_STATIC_TEST = 1: draws the static 3A test screen once at startup.
    TFT_STATIC_TEST = 0: live polygraph screen (SCREEN.c, task 3B):
      sweeping PPG plot (needs PPG_PROCESS = 1), sweeping GSR plot (needs
      RUN_FPGA = 1), heart rate / GSR change / SCR events, a calibration
      countdown, and the stress score bar ("--" until screenSetScore, 4C).
      TIMING_PIN is high while the screen is being drawn: measure it on the
      scope (each pulse = one plot column or one number redraw).

  The "P," / "G," prefixes let a Python script split the two streams.
*/

#include <stdio.h>
#include "main.h"
#include "STM32L432KC_I2C.h"
#include "MAX30102.h"
#include "FPGA_FRAME.h"
#include "PPG_PROC.h"
#include "UART_PRINT.h"
#include "ILI9488.h"
#include "SCREEN.h"
#include "SESSION.h"
#include "SCORE.h"

#define RUN_PPG           1      // 1 = run the MAX30102 test
#define PPG_PROCESS       1      // 1 = beat detection + HR on the IR channel
#define PPG_SYNTHETIC     0      // 1 = stored synthetic PPG instead of the sensor
#define PRINT_TO_UART     1      // 1 = printf to USART2 (ST-LINK COM port)
#define RUN_FPGA          1      // 1 = run the FPGA link test
#define RUN_TFT           1      // 1 = use the TFT display
#define TFT_STATIC_TEST   0      // 1 = 3A test screen, 0 = live polygraph screen (3B)
#define TIMING_PIN        PA0   // high while the screen is drawn (scope)
#define LIVE_SCREEN       (RUN_TFT && !TFT_STATIC_TEST)
#define COUNTER_TEST      0      // 1 = FPGA is running top_1e_link.sv
#define FRAME_PERIOD_MS   10
#define STATS_EVERY       100    // frames between stats lines (100 = 1 s)
#define PATTERN_BASELINE  0b0001001000110100   // must match top_1e_link.sv
#define CAL_PIN           PA1    // -> FPGA mcu_cal (high = calibrating)
#define CAL_SETTLE_TICKS  1300   // raise mcu_cal 13 s into calibration (FPGA averages the last ~16 s)
#define START_PIN         PA8     // Start button to GND (A2 on the Nucleo-32)
#define RESET_PIN         PA12    // Reset button to GND (A3 on the Nucleo-32)
#define AUTO_START        0      // 1 = press Start once at boot (no buttons needed)

#if PRINT_TO_UART
#undef  putchar
#define printf  uartPrintf
#define putchar uartPutchar
#endif

#if PPG_SYNTHETIC
#include "PPG_SYNTH.h"
#endif

static void printBinaryFrame(const uint8_t buf[FRAME_LEN]) {
    for (int i = 0; i < FRAME_LEN; i++) {
        for (int b = 7; b >= 0; b--) putchar((buf[i] >> b) & 1 ? '1' : '0');
        putchar(' ');
    }
    putchar('\n');
}

// Checks one counter-pattern sample. Returns 1 if every field matches.
static int checkPattern(const GsrFrame *f) {
    int16_t n = f->raw;
    return f->filtered  == (int16_t) (-n)
        && f->baseline  == (int16_t) PATTERN_BASELINE
        && f->delta     == (int16_t) (n - PATTERN_BASELINE)
        && f->scr_count == (uint8_t) n
        && f->scr_amp   == (uint16_t) n
        && ((f->status & STATUS_SCR_ACTIVE) != 0) == (n & 1);
}

// Input with the internal pull-up (pinResistor is declared in the GPIO
// library but not implemented, so set PUPDR directly: 01 = pull-up).
static void buttonPinInit(int pin) {
    pinMode(pin, GPIO_INPUT);
    GPIO_TypeDef *port = gpioPinToBase(pin);
    int off = gpioPinOffset(pin);
    port->PUPDR &= ~(0b11u << (2 * off));
    port->PUPDR |=  (0b01u << (2 * off));
}

#if LIVE_SCREEN
static int screenPhase(SessionState st) {
    switch (st) {
        case SESSION_CALIBRATE: return SCREEN_CAL;
        case SESSION_QUESTION:  return SCREEN_LIVE;
        case SESSION_DONE:      return SCREEN_DONE;
        default:                return SCREEN_IDLE;
    }
}
#endif

// A score part (0..1, or -1 if left out) as a whole percent for printing
static int pct(float part) {
    return part < 0 ? -1 : (int) (part * 100 + 0.5f);
}


int main(void) {
    configureFlash();
    configureClock();          // 80 MHz
    gpioEnable(GPIO_PORT_A);
    gpioEnable(GPIO_PORT_B);
#if PRINT_TO_UART
    initUARTPrint();           // before the first printf
#endif

    // ---------------- TFT test screen (3A) ----------------
#if RUN_TFT
    tftInit();
#if TFT_STATIC_TEST
    tftTestScreen();
    printf("TFT: test screen drawn\n");
#else
    screenInit();                             // "Press Start"
    pinMode(TIMING_PIN, GPIO_OUTPUT);
    digitalWrite(TIMING_PIN, PIO_LOW);
    printf("TFT: polygraph screen ready\n");
#endif
#endif

    // ---------------- MAX30102 setup ----------------
    int ppg_ok = 0;
    uint32_t red[MAX_SAMPLES];
    uint32_t ir[MAX_SAMPLES];

#if RUN_PPG && PPG_SYNTHETIC
    printf("PPG source: synthetic table, %d samples (%d s), looping\n",
           PPG_SYNTH_LEN, PPG_SYNTH_LEN / 100);
    ppg_ok = 1;
    uint32_t synthIdx = 0;
#elif RUN_PPG
    initI2C();
    int id = readPartID();
    if (id < 0) {
        printf("No ACK from MAX30102 (continuing without PPG)\n");
    } else {
        printf("PART_ID = 0x%X (expect 0x15)\n", id);
        if (initMAX30102()) {
            printf("MAX30102 init failed (continuing without PPG)\n");
        } else {
            printf("MAX30102 configured: SpO2 mode, 100 samples/s\n");
            ppg_ok = 1;
        }
    }
#endif

    PpgProc ppg;
    PpgBeat beat;
    int     had_finger = 0;
    ppgReset(&ppg);

    // ---------------- FPGA link setup ----------------
#if RUN_FPGA
    initFPGALink();
    printf("FPGA link: SPI1 mode 0, 1.25 MHz, frame every %d ms\n", FRAME_PERIOD_MS);
    printf("G,seq,raw,filtered,baseline,delta,status,scr_count,scr_amp\n");
#endif

    // ---------------- session, buttons, score ----------------
    // CAL_PIN stays low until Start: the FPGA only builds its baseline while
    // it is high.
    pinMode(CAL_PIN, GPIO_OUTPUT);
    digitalWrite(CAL_PIN, PIO_LOW);
    buttonPinInit(START_PIN);
    buttonPinInit(RESET_PIN);

    Session   sess;
    Button    startBtn, resetBtn;
    Score     score;
    Responses resp;
    sessionInit(&sess);
    buttonInit(&startBtn);
    buttonInit(&resetBtn);
    scoreReset(&score);
    respReset(&resp);

    uint32_t loops      = 0;      // loop passes since power-up (one every 10 ms)
    uint8_t  lastScr    = 0;      // FPGA scr_count in the latest frame
    uint8_t  scrStart   = 0;      // FPGA scr_count when questioning began
    int      scoreNow   = -1;
    int16_t  lastFiltered = 0;    // latest filtered GSR, 0 = none yet
    // questioning summary
    uint32_t qScoreSum  = 0, qScoreN = 0;
    int      qPeak      = -1;
    float    qHrSum     = 0;
    int32_t  qGsrSum    = 0;      // sum of GSR delta while questioning
    uint32_t qGsrN      = 0;      //   (2 min x 32 Hz x 32767 fits in 32 bits)
    uint32_t qHrN       = 0;
    printf("# READY (press Start)\n");

    initFrameTimer(FRAME_PERIOD_MS);

    uint8_t  buf[FRAME_LEN];
    GsrFrame f;
    uint32_t frames = 0, hdr_err = 0, csum_err = 0, seq_gaps = 0;
    uint32_t samples = 0;
    int      have_prev = 0;       // have a good previous frame (for seq)
    uint8_t  prev_seq = 0;
#if COUNTER_TEST
    uint32_t sample_skips = 0, pattern_err = 0;
    int      have_prev_raw = 0;   // have a previous sample (for raw)
    int16_t  prev_raw = 0;
#endif

    while (1) {
        waitFramePeriod();       // everything below runs once every 10 ms

        // ---------------- session (4B) ----------------
        // Runs here, before any "continue", so every pass is counted.
        loops++;
        int startPress = buttonPressed(&startBtn, digitalRead(START_PIN));
        int resetPress = buttonPressed(&resetBtn, digitalRead(RESET_PIN));
#if AUTO_START
        if (loops == 1) startPress = 1;
#endif

        switch (sessionStep(&sess, startPress, resetPress)) {
            case SESSION_EV_CAL_START:
                scoreReset(&score);
                printf("# CAL START (sit still for 30 s)\n");
#if LIVE_SCREEN
                screenHideSummary();               // back to the live plots
#endif
                break;

            case SESSION_EV_QUESTION_START:
                digitalWrite(CAL_PIN, PIO_LOW);    // FPGA holds its baseline
                scoreEndCal(&score);
                scrStart  = lastScr;               // SCR events count from here
                qScoreSum = 0; qScoreN = 0; qPeak = -1;
                qHrSum    = 0; qHrN    = 0;
                qGsrSum   = 0; qGsrN   = 0;
                printf("# CAL END\n");
                printf("# BASELINE hr_x10=%d hr_sd_x10=%d (%s) rmssd_x10=%d (%s) "
                       "gsr_sd=%d gsr_range=%d (%s)\n",
                       (int) (score.hrBase * 10 + 0.5f), (int) (score.hrSd * 10 + 0.5f),
                       score.hrOk ? "ok" : "too few beats",
                       (int) (score.rmBase * 10 + 0.5f), score.rmOk ? "ok" : "too few",
                       (int) (score.gsrSd + 0.5f), (int) (score.gsrRange + 0.5f),
                       score.gsrOk ? "ok" : "no GSR");
                printf("# QUESTION START (2 min)\n");
                respReset(&resp);
                respStart(&resp, 0, lastFiltered);   // question 1 (warm-up)
                printf("# Q,1\n");
                break;

            case SESSION_EV_NEXT_QUESTION: {
                int q = sessionQuestion(&sess);      // 2..6
                respStart(&resp, q - 1, lastFiltered);
                printf("# Q,%d\n", q);
                break;
            }

            case SESSION_EV_DONE: {
                printf("# SESSION DONE mean_score=%d peak_score=%d scr_events=%lu "
                       "hr_base_x10=%d hr_mean_x10=%d\n",
                       qScoreN ? (int) ((qScoreSum + qScoreN / 2) / qScoreN) : -1,
                       qPeak, score.scrEvents,
                       (int) (score.hrBase * 10 + 0.5f),
                       qHrN ? (int) (qHrSum / qHrN * 10 + 0.5f) : 0);

                int big = respBiggest(&resp);
                printf("# RESULT");
                for (int i = 0; i < SESSION_NUM_Q; i++) {
                    int p;
                    if (respPercent(&resp, i, &p)) printf(" Q%d=%+d%%", i + 1, p);
                    else                           printf(" Q%d=--", i + 1);
                }
                if      (big >= 1)              printf(" biggest=Q%d\n", big + 1);
                else if (big == RESP_TOO_CLOSE) printf(" biggest=too_close\n");
                else                            printf(" biggest=none\n");

                // averages over the whole questioning period
                int haveHr   = qHrN > 0 && score.hrOk;
                int hrChange = 0;
                if (haveHr) {                        // round to nearest, either sign
                    float d  = qHrSum / qHrN - score.hrBase;
                    hrChange = (int) (d >= 0 ? d + 0.5f : d - 0.5f);
                }
                int haveGsr  = qGsrN > 0;
                int gsrAvg   = 0;
                if (haveGsr) {                       // round to nearest, either sign
                    int32_t n = (int32_t) qGsrN;
                    gsrAvg = (int) ((qGsrSum >= 0 ? qGsrSum + n / 2 : qGsrSum - n / 2) / n);
                }
                if (haveHr) printf("# AVERAGES hr_change=%+d", hrChange);
                else        printf("# AVERAGES hr_change=--");
                if (haveGsr) printf(" gsr_delta_avg=%+d\n", gsrAvg);
                else         printf(" gsr_delta_avg=--\n");
#if LIVE_SCREEN
                ScreenSummary sm;
                for (int i = 0; i < SCREEN_NUM_Q; i++) {
                    sm.valid[i] = respPercent(&resp, i, &sm.pct[i]);
                    if (!sm.valid[i]) sm.pct[i] = 0;
                }
                sm.biggest  = big;
                sm.haveHr   = haveHr;
                sm.hrChange = hrChange;
                sm.haveGsr  = haveGsr;
                sm.gsrAvg   = gsrAvg;
                screenShowSummary(&sm);
#endif
                break;
            }

            case SESSION_EV_RESET:
                digitalWrite(CAL_PIN, PIO_LOW);
                scoreReset(&score);                // MCU baselines cleared
                scrStart = lastScr;
                printf("# RESET (press Start)\n");
#if LIVE_SCREEN
                screenSetScore(-1);
                screenHideSummary();
                screenSetGsr(0, 0);
#endif
                break;

            default:
                break;
        }
        // Let the electrodes settle for 13 s, then let the FPGA average the
        // rest of calibration into its baseline.
        if (sess.state == SESSION_CALIBRATE && sess.ticks == CAL_SETTLE_TICKS)
            digitalWrite(CAL_PIN, PIO_HIGH);
        // ---------------- response score (4C) ----------------
        scoreNow = scoreTick(&score);              // -1 unless questioning
        if (sess.state == SESSION_QUESTION) {
            if (scoreNow >= 0) {
                qScoreSum += (uint32_t) scoreNow;
                qScoreN++;
                if (scoreNow > qPeak) qPeak = scoreNow;
            }
            if (sess.ticks % 100 == 0) {           // once per second
                printf("S,%lu,%d,%d,%d,%lu,%d,%d,%d,%d\n",
                       sess.ticks / 100, scoreNow,
                       (int) (score.hr * 10 + 0.5f), score.delta, score.scrEvents,
                       pct(score.cHr), pct(score.cHrv), pct(score.cGsr), pct(score.cScr));
            }
        }

#if LIVE_SCREEN
        // while questioning, count down the current question's 20 s instead
        // of the whole 2 min, so the questioner knows when the next one comes
        screenSetPhase(screenPhase(sess.state),
                       sess.state == SESSION_QUESTION ? sessionSlotSecondsLeft(&sess)
                                                      : sessionSecondsLeft(&sess));
        screenSetQuestion(sessionQuestion(&sess));
        if (sess.state == SESSION_QUESTION) screenSetScore(scoreNow);   // frozen when DONE

        // redraw at most one changed item (HR, delta, SCR count, status, score)
        digitalWrite(TIMING_PIN, PIO_HIGH);
        screenUpdate(loops);
        digitalWrite(TIMING_PIN, PIO_LOW);
#endif

        // ---------------- PPG: drain whatever the sensor has ----------------
        if (ppg_ok) {
#if PPG_SYNTHETIC
            // one stored sample per 10 ms pass = 100 Hz, like the sensor
            int n = 1;
            red[0] = 0;
            ir[0]  = ppgSynth[synthIdx];
            synthIdx = (synthIdx + 1) % PPG_SYNTH_LEN;
#else
            int n = readPPG(red, ir, MAX_SAMPLES);
#endif
            for (int i = 0; i < n; i++) {
                printf("P,%lu,%lu\n", red[i], ir[i]);
#if PPG_PROCESS
                if (ppgProcess(&ppg, ir[i], &beat)) {
                    if (beat.hr_bpm > 0) {
                        scoreBeat(&score, beat.hr_bpm, ppgRmssd(&ppg));
                        if (sess.state == SESSION_QUESTION) {
                            qHrSum += beat.hr_bpm;
                            qHrN++;
                        }
                    }
                    // age = samples between the peak and now (for plotting)
                    printf("B,%lu,%u,%d,%d,%lu\n", beat.idx, beat.ibi_ms,
                           (int) (beat.hr_bpm * 10 + 0.5f),
                           (int) (ppgRmssd(&ppg) * 10 + 0.5f),
                           ppg.n - 1 - beat.idx);
#if LIVE_SCREEN
                    screenSetHR(beat.hr_bpm);
#endif
                }
                if (ppg.finger != had_finger) {
                    printf("%s", ppg.finger ? "# finger on\n" : "# finger off\n");
                    had_finger = ppg.finger;
                    if (!ppg.finger) scoreNoFinger(&score);
#if LIVE_SCREEN
                    if (!ppg.finger) screenSetHR(0);   // finger off: show "--"
#endif
                }
#if LIVE_SCREEN
                // one PPG plot column per sample (flat line until a finger is on)
                digitalWrite(TIMING_PIN, PIO_HIGH);
                screenPpgSample(ppg.y, ppg.env);
                digitalWrite(TIMING_PIN, PIO_LOW);
#endif
#endif
            }
        }

#if RUN_FPGA
        // ---------------- GSR: read one frame from the FPGA ----------------
        readFPGAFrame(buf);
        frames++;

        int result = parseFPGAFrame(buf, &f);
        if (result != FRAME_OK) {
            if (result == FRAME_BAD_HEADER) hdr_err++;
            else                            csum_err++;
            printf("BAD FRAME (%s): ", result == FRAME_BAD_HEADER ? "header" : "checksum");
            printBinaryFrame(buf);
            have_prev = 0;        // can't trust seq/raw after a bad frame
                #if COUNTER_TEST
                    have_prev_raw = 0;
                #endif
            continue;
        }

        // Every frame the FPGA sends bumps seq by 1, so a gap means a frame
        // was lost on the wire (not just that the MCU was slow).
        if (have_prev && f.seq != (uint8_t) (prev_seq + 1)) seq_gaps++;
        prev_seq  = f.seq;
        have_prev = 1;

        if (f.status & STATUS_NEW_SAMPLE) {
            samples++;
#if COUNTER_TEST
            if (!checkPattern(&f)) {
                pattern_err++;
                printf("PATTERN ERROR: ");
                printBinaryFrame(buf);
            }
            // raw should go up by exactly 1 per sample; a bigger jump means
            // the MCU missed a sample (too slow), not a link error.
            if (have_prev_raw && f.raw != (int16_t) (prev_raw + 1)) sample_skips++;
            prev_raw      = f.raw;
            have_prev_raw = 1;
#endif
            scoreGsr(&score, f.filtered, f.delta, f.scr_count, f.scr_amp);
            lastFiltered = f.filtered;
            if (sess.state == SESSION_QUESTION) {
                respSample(&resp, f.filtered, sess.ticks % SESSION_SLOT_TICKS);
                qGsrSum += f.delta;
                qGsrN++;
            }
            lastScr = f.scr_count;
            printf("G,%u,%d,%d,%d,%d,%u,%u,%u\n",
                   f.seq, f.raw, f.filtered, f.baseline, f.delta,
                   f.status, f.scr_count, f.scr_amp);
#if LIVE_SCREEN
            // one GSR plot column per new sample (32 Hz)
            digitalWrite(TIMING_PIN, PIO_HIGH);
            screenGsrSample(f.filtered);
            digitalWrite(TIMING_PIN, PIO_LOW);
            // SCR events since questioning began (uint8_t math handles the wrap)
            screenSetGsr(f.delta, (uint8_t) (f.scr_count - scrStart));
#endif
        }

        if (frames % STATS_EVERY == 0) {
            printf("# frames=%lu samples=%lu hdr_err=%lu csum_err=%lu seq_gaps=%lu",
                   frames, samples, hdr_err, csum_err, seq_gaps);
#if COUNTER_TEST
            printf(" pattern_err=%lu sample_skips=%lu", pattern_err, sample_skips);
#endif
            printf("\n");
        }
#endif
    }
}
