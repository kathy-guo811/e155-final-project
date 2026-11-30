// PLOT.c
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026
//
// Sweeping waveform plot on the TFT (task 3B). See PLOT.h.
//
// Layout of one region (y0 = top row):
//   y0                    border (gray)
//   y0+1  .. y0+12        label strip (never erased by the sweep)
//   y0+13 .. y0+78        trace area, 66 rows
//   y0+79                 border (gray)

#include "PLOT.h"
#include "ILI9488.h"

#define TRACE_TOP(p)    ((p)->y0 + 1 + PLOT_LABEL_H)
#define TRACE_BOTTOM(p) ((p)->y0 + PLOT_HEIGHT - 2)
#define TRACE_H(p)      (TRACE_BOTTOM(p) - TRACE_TOP(p) + 1)

void plotInit(Plot *p, int y0, const char *label, uint32_t color) {
    p->y0     = y0;
    p->color  = color;
    p->x      = PLOT_X_FIRST;
    p->prev_y = (TRACE_TOP(p) + TRACE_BOTTOM(p)) / 2;   // start in the middle

    tftFillRect(0, y0, TFT_WIDTH, PLOT_HEIGHT, BLACK);
    tftDrawRect(0, y0, TFT_WIDTH, PLOT_HEIGHT, GRAY);
    tftDrawString(4, y0 + 3, label, color, BLACK, 1);
}

// Converts a value to a screen row inside the trace area.
static int valueToRow(Plot *p, float value, float scale) {
    int middle = (TRACE_TOP(p) + TRACE_BOTTOM(p)) / 2;
    int half   = TRACE_H(p) / 2 - 1;

    if (scale < 1.0f) scale = 1.0f;          // avoid dividing by ~0
    int row = middle - (int) (value / scale * half);   // up is a smaller row

    if (row < TRACE_TOP(p))    row = TRACE_TOP(p);      // cut off at the edges
    if (row > TRACE_BOTTOM(p)) row = TRACE_BOTTOM(p);
    return row;
}

void plotAddSample(Plot *p, float value, float scale) {
    int y = valueToRow(p, value, scale);

    // 1. Erase the column PLOT_GAP ahead, so there is always a blank gap in
    //    front of the cursor (the columns in between were erased earlier).
    int ahead = p->x + PLOT_GAP;
    if (ahead > PLOT_X_LAST) ahead = ahead - PLOT_X_LAST + PLOT_X_FIRST - 1;   // wrap
    tftFillRect(ahead, TRACE_TOP(p), 1, TRACE_H(p), BLACK);

    // 2. Draw a vertical line from the previous point to this one so steep
    //    parts have no gaps. +2 makes the trace 2 pixels thick.
    //    (This column is already blank: it was the "ahead" column 4 samples ago.)
    int top    = (y < p->prev_y) ? y : p->prev_y;
    int bottom = (y < p->prev_y) ? p->prev_y : y;
    int h = bottom - top + 2;
    if (top + h - 1 > TRACE_BOTTOM(p)) h = TRACE_BOTTOM(p) - top + 1;   // stay inside
    tftFillRect(p->x, top, 1, h, p->color);

    // 3. Move right, wrapping at the edge
    p->prev_y = y;
    p->x++;
    if (p->x > PLOT_X_LAST) p->x = PLOT_X_FIRST;
}
