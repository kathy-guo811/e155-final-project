// PLOT.h
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026
//
// Sweeping waveform plot on the TFT (task 3B).
//
// Each new sample draws ONE column, then the cursor moves right by 1 pixel.
// At the right edge it wraps back to the left and draws over the old trace,
// like a heart monitor. A small blank gap just ahead of the cursor shows
// where the newest sample is.
//
// The same code works for any region, so the GSR plot can use it too:
//   Plot ppgPlot;
//   plotInit(&ppgPlot, 116, "PPG", CYAN);
//   ... every sample: plotAddSample(&ppgPlot, value, scale);

#ifndef PLOT_H
#define PLOT_H

#include <stdint.h>

#define PLOT_HEIGHT    80      // whole region, including the border
#define PLOT_LABEL_H   12      // strip at the top kept for the label
#define PLOT_GAP       4       // blank columns kept ahead of the cursor
#define PLOT_X_FIRST   1       // first column inside the border
#define PLOT_X_LAST    478     // last column inside the border

typedef struct {
    int      y0;         // top row of the region on screen
    uint32_t color;      // trace color
    int      x;          // column the next sample is drawn in
    int      prev_y;     // screen row of the previous sample
} Plot;

/* Draws the empty region (border + label) and resets the cursor.
 *    -- y0: top row of the 480 x PLOT_HEIGHT region
 *    -- label: short name drawn in the top-left corner
 *    -- color: trace and label color */
void plotInit(Plot *p, int y0, const char *label, uint32_t color);

/* Draws one sample and moves the cursor right by one column.
 *    -- value: the sample (0 is drawn in the middle of the region)
 *    -- scale: the value that should reach the top of the region.
 *              Values above it are cut off at the edge. */
void plotAddSample(Plot *p, float value, float scale);

#endif
