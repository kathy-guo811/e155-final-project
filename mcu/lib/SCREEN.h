// SCREEN.h
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026 (new layout and fonts 12/2/2026, session phases 12/5/2026,
//             question number and results bars 12/8/2026)
//
// The polygraph screen (task 3B) on the 480x320 TFT.
//
//   y   0- 25  "GSR" label ..... status (Press Start / Calibrating / Live / Done)
//   y  32-100  GSR trace (sky blue)
//   y 110-202  "PPG" label, PPG trace (rose)
//   y 212      divider
//   y 224-267  Heart rate | GSR change | SCR events
//   y 278      divider
//   y 285-310  Stress score bar and percent
//
// Plots: call the sample functions as samples arrive (PPG 100 Hz, GSR 32 Hz).
// Each new sample (or average of SCREEN_xxx_PER_COL samples) draws one column.
//
// Numbers, status and score: the set functions only store the value.
// screenUpdate() redraws an item only if it changed, at most once per second
// each, and never more than one item per call, so no single 10 ms loop pass
// gets a big spike (a big-number redraw is a few ms over SPI).

#ifndef SCREEN_H
#define SCREEN_H

#include <stdint.h>

// Samples averaged into one plot column (one column = one pixel, 452 columns).
// GSR 32 Hz, 1 per column -> about 14 s across the screen.
// PPG 100 Hz, 1 per column -> about 4.5 s across.
#define SCREEN_GSR_PER_COL  1
#define SCREEN_PPG_PER_COL  1

// Session phases for screenSetPhase (task 4B)
#define SCREEN_IDLE  0    // "Press Start"
#define SCREEN_CAL   1    // "Calibrating · N s"
#define SCREEN_LIVE  2    // "Live · N s" (or "Live" with seconds_left = 0)
#define SCREEN_DONE  3    // "Done", numbers and score stay frozen

/* Clears the screen and draws everything that never changes. Call after
 * tftInit(). Starts in the idle state with every number "--". */
void screenInit(void);

/* One filtered PPG sample (ppg.y) and the beat envelope (ppg.env). */
void screenPpgSample(float y, float env);

/* One filtered GSR sample from the FPGA frame. */
void screenGsrSample(int16_t filtered);

/* Store new values. hr_bpm <= 0 shows "--". */
void screenSetHR(float hr_bpm);
void screenSetGsr(int16_t delta, uint8_t scr_count);

/* Session phase and its countdown. In IDLE and CAL the score and GSR change
 * show "--". Safe to call every loop pass (only redraws when it changes). */
void screenSetPhase(int phase, int seconds_left);

/* Older shortcut: seconds_left > 0 is CAL with that countdown, 0 is LIVE. */
void screenSetCalibrating(int seconds_left);

/* Question number while questioning (status shows "Question 3 · 12 s"),
 * 0 for none (status shows "Live"). Safe to call every loop pass. */
void screenSetQuestion(int q);

/* Stress score 0..100 for the bar (task 4C). Until this is called with a
 * value >= 0, the score shows "--". A negative value goes back to "--". */
void screenSetScore(int percent);

/* Call once per 10 ms loop pass, with the pass count. Redraws at most one
 * changed item per call. */
void screenUpdate(uint32_t loops);

// End-of-session results (shown over the two plots when the session is Done):
// one bar per question, GSR response as a percent of where it started.
// Question 1 is the warm-up: drawn dim and never picked as the biggest.
#define SCREEN_NUM_Q  6         // must match SESSION_NUM_Q

typedef struct {
    int pct[SCREEN_NUM_Q];      // response of each question, percent (can be < 0)
    int valid[SCREEN_NUM_Q];    // 0 = no data: no bar, "--"
    int biggest;                // question index 1..5 with the biggest response,
                                // -1 = too close to call, -2 = no response
                                // (same values as respBiggest in SESSION.h)
    // Averages over the whole questioning period, shown in the HR and GSR
    // columns while the results are up (labels become "Avg HR change" and
    // "Avg GSR Δ"; the live values come back on Start or Reset)
    int hrChange, haveHr;       // avg HR while questioning - resting HR (bpm)
    int gsrAvg,   haveGsr;      // avg GSR delta while questioning (codes)
} ScreenSummary;

/* Covers the plot area with the results. Drawn in small steps from
 * screenUpdate so no single loop pass takes long; the plots pause while it
 * shows. Bars are scaled so the biggest change reaches the edge of the bar
 * area; a drop is drawn below the zero line. */
void screenShowSummary(const ScreenSummary *s);

/* Clears the summary and restarts both plots. Does nothing if none is shown.
 * Call on Start and Reset. */
void screenHideSummary(void);

#endif
