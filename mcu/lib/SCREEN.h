// SCREEN.h
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026 (new layout and fonts 12/2/2026, session phases 12/5/2026)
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

/* Stress score 0..100 for the bar (task 4C). Until this is called with a
 * value >= 0, the score shows "--". A negative value goes back to "--". */
void screenSetScore(int percent);

/* Call once per 10 ms loop pass, with the pass count. Redraws at most one
 * changed item per call. */
void screenUpdate(uint32_t loops);

// End-of-session summary (shown over the two plots when the session is Done)
typedef struct {
    int meanScore, peakScore;   // response score 0..100, -1 = none
    int scrEvents;              // SCRs during questioning
    int hrBase, hrMean;         // bpm at baseline / during questioning, 0 = none
    int peakDelta;              // biggest GSR change (codes)
    int haveDelta;              // 0 = no GSR data, show "--"
} ScreenSummary;

/* Covers the plot area with the summary. Drawn a few rows per screenUpdate
 * call so no single loop pass takes long; the plots pause while it shows. */
void screenShowSummary(const ScreenSummary *s);

/* Clears the summary and restarts both plots. Does nothing if none is shown.
 * Call on Start and Reset. */
void screenHideSummary(void);

#endif
