/*
File: main.c
Authors: Ishita Raje (MAX30102 test), Kathy Guo (FPGA link test, 1E)
Date: 11/16/2026 (calibration pin added 11/28/2026,
      UART output and PPG beat detection 2A/2B added 11/29/2026) (calibration pin added 11/28/2026)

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

  Calibration: CAL_PIN drives the FPGA's mcu_cal input. It is high for the
    first 30 s after reset (FPGA averages the resting GSR into the baseline,
    SCR detection off), then low for the rest of the run. Sit still until
    "# CAL END" prints.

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

#define RUN_PPG           1      // 1 = run the MAX30102 test
#define PPG_PROCESS       1      // 1 = beat detection + HR on the IR channel
#define PPG_SYNTHETIC     0      // 1 = stored synthetic PPG instead of the sensor
#define PRINT_TO_UART     1      // 1 = printf to USART2 (ST-LINK COM port)
#define RUN_FPGA          1      // 1 = run the FPGA link test
#define RUN_TFT           1      // 1 = use the TFT display
#define TFT_STATIC_TEST   0      // 1 = 3A test screen, 0 = live polygraph screen (3B)
#define TIMING_PIN        PA12   // high while the screen is drawn (scope)
#define LIVE_SCREEN       (RUN_TFT && !TFT_STATIC_TEST)
#define COUNTER_TEST      0      // 1 = FPGA is running top_1e_link.sv
#define FRAME_PERIOD_MS   10
#define STATS_EVERY       100    // frames between stats lines (100 = 1 s)
#define PATTERN_BASELINE  0b0001001000110100   // must match top_1e_link.sv
#define CAL_PIN           PA8    // -> FPGA mcu_cal (high = calibrating)
#define CAL_FRAMES        3000   // 30 s / 10 ms per loop pass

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
    screenInit();
    screenSetCalibrating(CAL_FRAMES / 100);   // "Calibrating · 30 s"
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

    // ---------------- calibration pin ----------------
    // Start calibrating right away: the FPGA builds the baseline while this is high.
    pinMode(CAL_PIN, GPIO_OUTPUT);
    digitalWrite(CAL_PIN, PIO_HIGH);
    int      calibrating = 1;
    uint32_t loops       = 0;     // loop passes since reset (one every 10 ms)
    printf("# CAL START (sit still for 30 s)\n");

    initFrameTimer(FRAME_PERIOD_MS);

    uint8_t  buf[FRAME_LEN];
    GsrFrame f;
    uint32_t frames = 0, hdr_err = 0, csum_err = 0, seq_gaps = 0;
    uint32_t samples = 0, sample_skips = 0, pattern_err = 0;
    int      have_prev = 0;       // have a good previous frame (for seq)
    int      have_prev_raw = 0;   // have a previous sample (for raw)
    uint8_t  prev_seq = 0;
    int16_t  prev_raw = 0;

    while (1) {
        waitFramePeriod();       // everything below runs once every 10 ms

        // ---------------- calibration: end after 30 s ----------------
        // Counted here, before any "continue", so every pass is counted.
        // The calibrating flag makes this happen only once.
        loops++;
        if (calibrating && loops >= CAL_FRAMES) {
            digitalWrite(CAL_PIN, PIO_LOW);
            calibrating = 0;
            printf("# CAL END\n");
#if LIVE_SCREEN
            screenSetCalibrating(0);
#endif
        }

#if LIVE_SCREEN
        // countdown: seconds left, rounded up (30 at the start, 1 at the end)
        if (calibrating) screenSetCalibrating((CAL_FRAMES - loops + 99) / 100);

        // stress score (task 4C): call screenSetScore(0..100) here once it
        // is computed. Until then the score shows "--".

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
            have_prev_raw = 0;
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
#endif
            prev_raw      = f.raw;
            have_prev_raw = 1;
            printf("G,%u,%d,%d,%d,%d,%u,%u,%u\n",
                   f.seq, f.raw, f.filtered, f.baseline, f.delta,
                   f.status, f.scr_count, f.scr_amp);
#if LIVE_SCREEN
            // one GSR plot column per new sample (32 Hz)
            digitalWrite(TIMING_PIN, PIO_HIGH);
            screenGsrSample(f.filtered);
            digitalWrite(TIMING_PIN, PIO_LOW);
            screenSetGsr(f.delta, f.scr_count);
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
