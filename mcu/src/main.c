/*
File: main.c
Authors: Ishita Raje (MAX30102), Kathy Guo (FPGA link, session, score, screen)
Date: 11/16/2026, last updated 12/10/2026

Multisensor polygraph, STM32 side. Everything runs in one 10 ms loop:
  1. Session (SESSION.c): buttons, IDLE -> CALIBRATE 30 s -> QUESTION 6 x 20 s
     -> DONE. Drives CAL_PIN -> FPGA mcu_cal so the FPGA builds its GSR baseline.
  2. Response score (SCORE.c): 0..100 from HR rise, HRV drop, GSR delta, SCRs.
  3. TFT (SCREEN.c): plots, numbers, countdown, score bar, results bars.
  4. PPG (I2C, MAX30102): beat detection in PPG_PROC.c -> HR and RMSSD.
  5. GSR (SPI1, FPGA): one 16-byte frame per pass (FPGA_FRAME.c).

UART output (USART2 = ST-LINK COM port, 115200 8N1), one line per event:
  P,red,ir                                         every PPG sample
  B,peak_index,ibi_ms,hr_x10,rmssd_x10,age         every heartbeat
  G,seq,raw,filtered,baseline,delta,status,scr_count,scr_amp   every GSR sample
  S,second,score,hr_x10,gsr_delta,scr_events,hr%,hrv%,gsr%,scr%  1/s while questioning
  # ...                                            status, results, link stats
*/

#include <stdio.h>
#include <math.h>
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

// ---------------- build options ----------------
#define RUN_PPG           1      // 1 = use the MAX30102
#define PPG_PROCESS       1      // 1 = beat detection + HR on the IR channel
#define PPG_SYNTHETIC     0      // 1 = stored synthetic PPG instead of the sensor
#define PRINT_TO_UART     1      // 1 = printf to USART2, 0 = SEGGER terminal
#define RUN_FPGA          1      // 1 = read GSR frames from the FPGA
#define RUN_TFT           1      // 1 = use the TFT display
#define TFT_STATIC_TEST   0      // 1 = static 3A test screen, 0 = live screen
#define LIVE_SCREEN       (RUN_TFT && !TFT_STATIC_TEST)
#define AUTO_START        0      // 1 = press Start once at boot (no buttons)

// ---------------- pins and timing ----------------
#define TIMING_PIN        PA0    // high while the screen is drawn (scope)
#define CAL_PIN           PA1    // -> FPGA mcu_cal (high = FPGA averages baseline)
#define START_PIN         PA8    // Start button to GND (A2 on the Nucleo-32)
#define RESET_PIN         PA12   // Reset button to GND (A3 on the Nucleo-32)
#define FRAME_PERIOD_MS   10
#define STATS_EVERY       100    // frames between link stats lines (100 = 1 s)
#define CAL_SETTLE_TICKS  1300   // raise mcu_cal 13 s into calibration, so the
                                 // FPGA averages the last ~16 s (electrodes settled)

#if PRINT_TO_UART
#undef  putchar
#define printf  uartPrintf
#define putchar uartPutchar
#endif

#if PPG_SYNTHETIC
#include "PPG_SYNTH.h"
#endif

// Run a screen draw with TIMING_PIN high, so its length shows on the scope
#define TIMED(call) do { digitalWrite(TIMING_PIN, PIO_HIGH); call; \
                         digitalWrite(TIMING_PIN, PIO_LOW); } while (0)

// ---------------- state shared by the loop steps ----------------
// Totals over the 2 min questioning period, for the end-of-session summary
typedef struct {
    uint32_t scoreSum, scoreN;
    int      scorePeak;          // -1 = no score yet
    float    hrSum;
    uint32_t hrN;
    int32_t  gsrSum;             // sum of GSR delta (2 min x 32 Hz x 32767 fits)
    uint32_t gsrN;
} QuestionStats;

// FPGA link health counters
typedef struct {
    uint32_t frames, samples, hdr_err, csum_err, seq_gaps;
    int      have_prev;          // have a good previous frame (for seq)
    uint8_t  prev_seq;
} LinkStats;

static Session       sess;
static Button        startBtn, resetBtn;
static Score         score;
static Responses     resp;
static QuestionStats qs;
static LinkStats     lnk;
static PpgProc       ppg;

static uint32_t loops        = 0;   // loop passes since power-up (one per 10 ms)
static uint8_t  lastScr      = 0;   // FPGA scr_count in the latest frame
static uint8_t  scrStart     = 0;   // FPGA scr_count when questioning began
static int16_t  lastFiltered = 0;   // latest filtered GSR
static int      ppg_ok       = 0;   // PPG source is working

// ---------------- small helpers ----------------
// float -> int, x10, rounded (for printing one decimal place as an integer)
static int x10(float x) { return (int) lroundf(x * 10.0f); }

// A score part (0..1, or -1 if left out) as a whole percent
static int pct(float part) { return part < 0 ? -1 : (int) lroundf(part * 100.0f); }

// Signed integer division rounded to nearest
static int32_t divRound(int32_t a, int32_t n) {
    return (a >= 0 ? a + n / 2 : a - n / 2) / n;
}

static void printBinaryFrame(const uint8_t buf[FRAME_LEN]) {
    for (int i = 0; i < FRAME_LEN; i++) {
        for (int b = 7; b >= 0; b--) putchar((buf[i] >> b) & 1 ? '1' : '0');
        putchar(' ');
    }
    putchar('\n');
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

// ---------------- setup ----------------
static void setupScreen(void) {
#if RUN_TFT
    tftInit();
#if TFT_STATIC_TEST
    tftTestScreen();                          // static 3A test screen
    printf("TFT: test screen drawn\n");
#else
    screenInit();                             // live screen, shows "Press Start"
    pinMode(TIMING_PIN, GPIO_OUTPUT);
    digitalWrite(TIMING_PIN, PIO_LOW);
    printf("TFT: polygraph screen ready\n");
#endif
#endif
}

static void setupPpg(void) {
#if RUN_PPG && PPG_SYNTHETIC
    printf("PPG source: synthetic table, %d samples (%d s), looping\n",
           PPG_SYNTH_LEN, PPG_SYNTH_LEN / 100);
    ppg_ok = 1;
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
    ppgReset(&ppg);
}

static void setupFpga(void) {
#if RUN_FPGA
    initFPGALink();
    printf("FPGA link: SPI1 mode 0, 1.25 MHz, frame every %d ms\n", FRAME_PERIOD_MS);
    printf("G,seq,raw,filtered,baseline,delta,status,scr_count,scr_amp\n");
#endif
}

static void setupSession(void) {
    pinMode(CAL_PIN, GPIO_OUTPUT);
    digitalWrite(CAL_PIN, PIO_LOW);   // low until calibration: FPGA keeps its baseline
    buttonPinInit(START_PIN);
    buttonPinInit(RESET_PIN);
    sessionInit(&sess);
    buttonInit(&startBtn);
    buttonInit(&resetBtn);
    scoreReset(&score);
    respReset(&resp);
}

// ---------------- 1. session ----------------
static void printBaseline(void) {
    printf("# BASELINE hr_x10=%d hr_sd_x10=%d (%s) rmssd_x10=%d (%s) "
           "gsr_sd=%d gsr_range=%d (%s)\n",
           x10(score.hrBase), x10(score.hrSd), score.hrOk ? "ok" : "too few beats",
           x10(score.rmBase), score.rmOk ? "ok" : "too few",
           (int) lroundf(score.gsrSd), (int) lroundf(score.gsrRange),
           score.gsrOk ? "ok" : "no GSR");
}

// End of questioning: print the results and show the bars on the screen
static void printSessionSummary(void) {
    printf("# SESSION DONE mean_score=%d peak_score=%d scr_events=%lu "
           "hr_base_x10=%d hr_mean_x10=%d\n",
           qs.scoreN ? (int) ((qs.scoreSum + qs.scoreN / 2) / qs.scoreN) : -1,
           qs.scorePeak, score.scrEvents, x10(score.hrBase),
           qs.hrN ? x10(qs.hrSum / qs.hrN) : 0);

    // GSR response per question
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
    int haveHr   = qs.hrN > 0 && score.hrOk;
    int hrChange = haveHr ? (int) lroundf(qs.hrSum / qs.hrN - score.hrBase) : 0;
    int haveGsr  = qs.gsrN > 0;
    int gsrAvg   = haveGsr ? (int) divRound(qs.gsrSum, (int32_t) qs.gsrN) : 0;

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
}

static void handleSession(void) {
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
            scrStart = lastScr;                // SCR events count from here
            qs = (QuestionStats) { .scorePeak = -1 };
            printf("# CAL END\n");
            printBaseline();
            printf("# QUESTION START (2 min)\n");
            respReset(&resp);
            respStart(&resp, 0, lastFiltered); // question 1 (warm-up)
            printf("# Q,1\n");
            break;

        case SESSION_EV_NEXT_QUESTION: {
            int q = sessionQuestion(&sess);    // 2..6
            respStart(&resp, q - 1, lastFiltered);
            printf("# Q,%d\n", q);
            break;
        }

        case SESSION_EV_DONE:
            printSessionSummary();
            break;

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
}

// ---------------- 2. response score ----------------
static int updateScore(void) {
    int now = scoreTick(&score);               // -1 unless questioning
    if (sess.state != SESSION_QUESTION) return now;

    if (now >= 0) {
        qs.scoreSum += (uint32_t) now;
        qs.scoreN++;
        if (now > qs.scorePeak) qs.scorePeak = now;
    }
    if (sess.ticks % 100 == 0) {               // once per second
        printf("S,%lu,%d,%d,%d,%lu,%d,%d,%d,%d\n",
               sess.ticks / 100, now, x10(score.hr), score.delta, score.scrEvents,
               pct(score.cHr), pct(score.cHrv), pct(score.cGsr), pct(score.cScr));
    }
    return now;
}

// ---------------- 3. screen ----------------
static void updateScreen(int scoreNow) {
#if LIVE_SCREEN
    // while questioning, count down the current question's 20 s instead of
    // the whole 2 min, so the questioner knows when the next one comes
    screenSetPhase(screenPhase(sess.state),
                   sess.state == SESSION_QUESTION ? sessionSlotSecondsLeft(&sess)
                                                  : sessionSecondsLeft(&sess));
    screenSetQuestion(sessionQuestion(&sess));
    if (sess.state == SESSION_QUESTION) screenSetScore(scoreNow);   // frozen when DONE

    // redraw at most one changed item (HR, delta, SCR count, status, score)
    TIMED(screenUpdate(loops));
#else
    (void) scoreNow;
#endif
}

// ---------------- 4. PPG ----------------
static void handlePpgSample(uint32_t red, uint32_t ir) {
    static int had_finger = 0;
    PpgBeat beat;

    printf("P,%lu,%lu\n", red, ir);
#if PPG_PROCESS
    if (ppgProcess(&ppg, ir, &beat)) {
        // ibi_ms = 0 means the beat was rejected (missed/extra beat) and
        // hr_bpm is the old value, so only real beats update HR.
        if (beat.ibi_ms > 0) {
            scoreBeat(&score, beat.hr_bpm, ppgRmssd(&ppg));
            if (sess.state == SESSION_QUESTION) {
                qs.hrSum += beat.hr_bpm;
                qs.hrN++;
            }
#if LIVE_SCREEN
            screenSetHR(beat.hr_bpm);
#endif
        }
        // age = samples between the peak and now (for plotting)
        printf("B,%lu,%u,%d,%d,%lu\n", beat.idx, beat.ibi_ms,
               x10(beat.hr_bpm), x10(ppgRmssd(&ppg)), ppg.n - 1 - beat.idx);
    }

    if (ppg.finger != had_finger) {
        had_finger = ppg.finger;
        printf(ppg.finger ? "# finger on\n" : "# finger off\n");
        if (!ppg.finger) {
            scoreNoFinger(&score);
#if LIVE_SCREEN
            screenSetHR(0);                    // show "--"
#endif
        }
    }

#if LIVE_SCREEN
    // one PPG plot column per sample (flat line until a finger is on)
    TIMED(screenPpgSample(ppg.y, ppg.env));
#endif
#endif
}

static void processPpg(void) {
    if (!ppg_ok) return;
#if PPG_SYNTHETIC
    // one stored sample per 10 ms pass = 100 Hz, like the sensor
    static uint32_t synthIdx = 0;
    handlePpgSample(0, ppgSynth[synthIdx]);
    synthIdx = (synthIdx + 1) % PPG_SYNTH_LEN;
#else
    // drain whatever the sensor's FIFO has
    uint32_t red[MAX_SAMPLES], ir[MAX_SAMPLES];
    int n = readPPG(red, ir, MAX_SAMPLES);
    for (int i = 0; i < n; i++) handlePpgSample(red[i], ir[i]);
#endif
}

// ---------------- 5. GSR from the FPGA ----------------
static void processGsr(void) {
#if RUN_FPGA
    uint8_t  buf[FRAME_LEN];
    GsrFrame f;

    readFPGAFrame(buf);
    lnk.frames++;

    int result = parseFPGAFrame(buf, &f);
    if (result != FRAME_OK) {
        if (result == FRAME_BAD_HEADER) lnk.hdr_err++;
        else                            lnk.csum_err++;
        printf("BAD FRAME (%s): ", result == FRAME_BAD_HEADER ? "header" : "checksum");
        printBinaryFrame(buf);
        lnk.have_prev = 0;                    // can't trust seq after a bad frame
        return;
    }

    // Every frame the FPGA sends bumps seq by 1, so a gap means a frame
    // was lost on the wire (not just that the MCU was slow).
    if (lnk.have_prev && f.seq != (uint8_t) (lnk.prev_seq + 1)) lnk.seq_gaps++;
    lnk.prev_seq  = f.seq;
    lnk.have_prev = 1;

    // GSR updates at 32 Hz but frames come at 100 Hz: skip repeats
    if (!(f.status & STATUS_NEW_SAMPLE)) return;

    lnk.samples++;
    scoreGsr(&score, f.filtered, f.delta, f.scr_count, f.scr_amp);
    lastFiltered = f.filtered;
    lastScr      = f.scr_count;
    if (sess.state == SESSION_QUESTION) {
        respSample(&resp, f.filtered, sess.ticks % SESSION_SLOT_TICKS);
        qs.gsrSum += f.delta;
        qs.gsrN++;
    }
    printf("G,%u,%d,%d,%d,%d,%u,%u,%u\n",
           f.seq, f.raw, f.filtered, f.baseline, f.delta,
           f.status, f.scr_count, f.scr_amp);

#if LIVE_SCREEN
    TIMED(screenGsrSample(f.filtered));        // one GSR plot column per sample
    // SCR events since questioning began (uint8_t math handles the wrap)
    screenSetGsr(f.delta, (uint8_t) (f.scr_count - scrStart));
#endif
#endif
}

static void printLinkStats(void) {
#if RUN_FPGA
    if (lnk.frames % STATS_EVERY == 0) {
        printf("# frames=%lu samples=%lu hdr_err=%lu csum_err=%lu seq_gaps=%lu\n",
               lnk.frames, lnk.samples, lnk.hdr_err, lnk.csum_err, lnk.seq_gaps);
    }
#endif
}

// ---------------- main ----------------
int main(void) {
    configureFlash();
    configureClock();          // 80 MHz
    gpioEnable(GPIO_PORT_A);
    gpioEnable(GPIO_PORT_B);
#if PRINT_TO_UART
    initUARTPrint();           // before the first printf
#endif

    setupScreen();
    setupPpg();
    setupFpga();
    setupSession();
    printf("# READY (press Start)\n");

    initFrameTimer(FRAME_PERIOD_MS);
    while (1) {
        waitFramePeriod();     // everything below runs once every 10 ms
        loops++;

        handleSession();       // 1. buttons, session events, CAL_PIN
        int scoreNow = updateScore();   // 2. response score
        updateScreen(scoreNow);         // 3. TFT
        processPpg();          // 4. heart rate (I2C)
        processGsr();          // 5. GSR frame from the FPGA (SPI1)
        printLinkStats();
    }
}