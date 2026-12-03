// SCREEN.h
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026
//
// The polygraph screen (task 3B): what goes where on the TFT.
//
//   y   0- 25  title + state (CAL / LIVE)
//   y  30-109  GSR plot (yellow, red while an SCR is in progress)
//   y 116-195  PPG plot (cyan)
//   y 204-253  HEART RATE | GSR DELTA | SCR COUNT
//   y 262-299  (score bar, 4C)
//
// Plots: call the sample functions as samples arrive (PPG 100 Hz, GSR 32 Hz).
// Numbers: the set functions only store the value. screenUpdate() redraws a
// number only if it changed, at most once per second each, and never more
// than one number per call, so no single 10 ms loop pass gets a big spike.

#ifndef SCREEN_H
#define SCREEN_H

#include <stdint.h>

/* Clears the screen and draws the layout. Call after tftInit(). */
void screenInit(void);

/* One filtered PPG sample (ppg.y) and the beat envelope (ppg.env). */
void screenPpgSample(float y, float env);

/* One filtered GSR sample from the FPGA frame. scr_active colors it red. */
void screenGsrSample(int16_t filtered, int scr_active);

/* Store new values. hr_bpm <= 0 shows "--". */
void screenSetHR(float hr_bpm);
void screenSetGsr(int16_t delta, uint8_t scr_count);
void screenSetCalibrating(int calibrating);

/* Call once per 10 ms loop pass, with the pass count. Redraws at most one
 * changed number per call. */
void screenUpdate(uint32_t loops);

#endif
