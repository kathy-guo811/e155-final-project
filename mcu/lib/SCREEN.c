// SCREEN.c
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026 (new layout and fonts 12/2/2026,
//             session phases for 4B added 12/5/2026,
//             end-of-session summary added 12/6/2026 by Kathy Guo,
//             question number in the status and results bars 12/8/2026,
//             average HR change and GSR delta on the results 12/8/2026)
//
// The polygraph screen (task 3B). See SCREEN.h for the layout.
//
// Everything is drawn with the ILI9488 driver (tftFillRect and friends).
// Text uses 1-bit Fira Sans fonts (fonts/*.h): each horizontal run of "on"
// pixels in a letter is one 1-pixel-tall tftFillRect, and the background
// behind the letters is not touched.
//
// Text positions are BASELINES (the line the letters sit on), not top-left.

#include <stdio.h>
#include <string.h>
#include "SCREEN.h"
#include "ILI9488.h"

#include "fonts/gfxfont.h"
#include "fonts/FiraSans_SemiBold12pt7b.h"
#include "fonts/FiraSans_Medium11pt7b.h"
#include "fonts/FiraSans_Medium14pt7b.h"
#include "fonts/FiraSans_SemiBold28pt7b.h"
#include "fonts/FiraSans_SemiBold36pt7b.h"

///////////////////////////////////////////////////////////////////////////////
// Fonts, colors and layout
///////////////////////////////////////////////////////////////////////////////

#define F_LABEL  (&FiraSans_SemiBold12pt7b)   // "GSR", "PPG", status
#define F_SMALL  (&FiraSans_Medium11pt7b)     // metric labels, "Response score"
#define F_UNIT   (&FiraSans_Medium14pt7b)     // "bpm"
#define F_SCORE  (&FiraSans_SemiBold28pt7b)   // score percent
#define F_BIG    (&FiraSans_SemiBold36pt7b)   // metric values

// 0xRRGGBB like ILI9488.h. C_ prefix so they don't clash with RED/GREEN there.
#define C_BG     0x080C16   //   8,  12,  22
#define C_TEXT   0xEBF0F8   // 235, 240, 248
#define C_DIM    0x768296   // 118, 130, 150
#define C_LINE   0x1E2636   //  30,  38,  54
#define C_TRACK  0x1C2434   //  28,  36,  52
#define C_SKY    0x6EB4FF   // 110, 180, 255   GSR
#define C_ROSE   0xFF78A0   // 255, 120, 160   PPG
#define C_GREEN  0x46CD6E   //  70, 205, 110
#define C_AMBER  0xFFBE5A   // 255, 190,  90
#define C_RED    0xFF5046   // 255,  80,  70

#define X_LEFT       14     // first content column
#define X_RIGHT      465    // last content column
#define X_END        466    // right-aligned text ends here
#define CONTENT_W    452    // X_RIGHT - X_LEFT + 1

#define STATUS_Y     20     // baseline of "GSR" and the status
#define GSR_TOP      32     // GSR plot rows 32..100
#define GSR_BOTTOM   100
#define PPG_LABEL_Y  122
#define PPG_TOP      134    // PPG plot rows 134..202
#define PPG_BOTTOM   202
#define GAP          6      // blank columns kept ahead of the trace cursor

#define DIVIDER1_Y   212
#define DIVIDER2_Y   278
#define SEP_TOP      224    // column separators, rows 224..267
#define SEP_H        44
#define DOT_Y        228    // top of the small metric dots
#define LABEL_Y      234    // metric label baseline
#define VALUE_Y      266    // metric value baseline
#define HR_X         14     // text start of each metric column
#define DELTA_X      178
#define SCR_X        328

#define SCORE_LABEL_Y 300
#define SCORE_Y      306    // percent baseline
#define BAR_X        100    // score bar: x 100..399, y 293..298
#define BAR_Y        293
#define BAR_W        300
#define BAR_H        6

// GSR plot scaling (ADC codes). The plot is centered on a slow running
// average of the signal, and scaled to the biggest recent swing.
#define GSR_CENTER_ALPHA  (1.0f / 256)   // running average, about 8 s at 32 Hz
#define GSR_ENV_DECAY     0.995f         // per sample, about 6 s at 32 Hz
#define GSR_MIN_SCALE     50.0f          // codes; small noise is not blown up

// PPG plot: same minimum as the beat threshold in PPG_PROC.h
#define PPG_MIN_SCALE     30.0f

// Redraw slots: each item may redraw once per 100 passes (1 s), and they are
// spread out so two never land in the same pass.
#define SLOT_HR      0
#define SLOT_DELTA   20
#define SLOT_SCR     40
#define SLOT_STATUS  60
#define SLOT_SCORE   80

///////////////////////////////////////////////////////////////////////////////
// State
///////////////////////////////////////////////////////////////////////////////

typedef struct {
    int      top, bottom;   // plot rows (gridlines at top, middle, bottom)
    uint32_t color;
    int      perCol;        // samples averaged into one column
    float    sum;           // samples added up so far for this column
    int      count;
    int      x;             // column the next point is drawn in
    int      prevY;         // row of the previous point, -1 = none yet
} Trace;

static Trace gsrTrace, ppgTrace;

// End-of-session results over the plot area (rows SUM_TOP..SUM_BOTTOM).
// Drawn and erased in small steps from screenUpdate so no pass runs long.
#define SUM_TOP        28
#define SUM_BOTTOM     208
#define SUM_ROWS_STEP  4       // rows cleared per pass (~4 ms at 10 MHz SPI)

// Results bars: 6 slots of 75 px across the 452 px content width
#define RES_TITLE_Y    50      // baseline of the title and the verdict
#define RES_TOP        72      // top of the bar area (tallest positive bar)
#define RES_BOTTOM     176     // bottom of the bar area (biggest drop)
#define RES_H          (RES_BOTTOM - RES_TOP)
#define RES_SLOT_W     75
#define RES_BAR_W      44
#define RES_LABEL_Y    204     // baseline of "Q1".."Q6"
#define RES_CHUNKS     4       // each bar is drawn in 4 pieces (one per pass)
#define RES_PARTS      (RES_CHUNKS + 1)   // + one pass for its two labels

enum { SUM_NONE, SUM_CLEAR_SHOW, SUM_DRAW, SUM_SHOWN, SUM_CLEAR_HIDE };
static int           sumState = SUM_NONE;
static int           sumRow;           // next row to clear
static int           sumLine;          // next drawing step
static ScreenSummary sum;
static int           resZeroY;         // row of the zero line
static int           resRange;         // percent that spans the whole bar area

static int   gsrStarted = 0;
static float gsrCenter  = 0;
static float gsrEnv     = 0;

static uint32_t barColor[BAR_W];    // gradient color of each bar column (LUT)
static int      barFill = 0;        // bar columns currently colored (0..300)

// Values to show, and whether they changed since the last redraw
static int     hr = 0;           static int hrDirty = 0;
static int16_t delta = 0;        static int deltaDirty = 0;
static int     scrCount = -1;    static int scrDirty = 0;      // -1 = no frame yet
static int     phase = SCREEN_IDLE;                           // session phase (4B)
static int     phaseSeconds = 0; static int statusDirty = 1;   // countdown, 0 = none
static int     question = 0;                                   // 1..6 while questioning, 0 = none
static int     avgMode = 0;      // 1 while the results show: HR and GSR columns show averages
static int     hrLabelAvg  = 0;  // which HR label is on screen (1 = "Avg HR change")
static int     gsrLabelAvg = 0;  // which GSR label is on screen (1 = "Avg GSR Δ")
static int     score = -1;       static int scoreDirty = 1;    // -1 = no score yet

// Text currently on screen, so it can be compared and erased
static char hrText[6]    = "--";
static char deltaText[8] = "--";
static char scrText[6]   = "--";
static char scoreText[6] = "";
static int  statusLeft   = X_END + 1;   // left edge of what the status covers

// Numbers (GSR change, score) are only meaningful once calibration is done.
static int showValues(void) {
    return phase == SCREEN_LIVE || phase == SCREEN_DONE;
}

///////////////////////////////////////////////////////////////////////////////
// Text
///////////////////////////////////////////////////////////////////////////////

// Returns the glyph for c, or 0 if c is not in the font.
static const GFXglyph *getGlyph(const GFXfont *f, char c) {
    if (c < f->first || c > f->last) return 0;
    return &f->glyph[c - f->first];
}

// Width of a string in pixels (sum of the cursor advances).
static int textWidth(const char *s, const GFXfont *f) {
    int w = 0;
    for (; *s; s++) {
        const GFXglyph *g = getGlyph(f, *s);
        if (g) w += g->xAdvance;
    }
    return w;
}

// Draws one glyph with its cursor at (x, baseline). Only the "on" pixels are
// drawn: each run of 1 bits in a row becomes one tftFillRect.
static void drawGlyph(int x, int baseline, const GFXfont *f, const GFXglyph *g,
                      uint32_t color) {
    const uint8_t *bits = f->bitmap + g->bitmapOffset;
    int left = x + g->xOffset;
    int top  = baseline + g->yOffset;
    int bit  = 0;                       // index into the glyph's bit string

    for (int row = 0; row < g->height; row++) {
        int runStart = -1;              // -1 = not inside a run
        for (int col = 0; col < g->width; col++) {
            int on = (bits[bit >> 3] >> (7 - (bit & 7))) & 1;
            bit++;
            if (on && runStart < 0) runStart = col;              // run begins
            if (!on && runStart >= 0) {                          // run ends
                tftFillRect(left + runStart, top + row, col - runStart, 1, color);
                runStart = -1;
            }
        }
        if (runStart >= 0)                                       // run reaches the edge
            tftFillRect(left + runStart, top + row, g->width - runStart, 1, color);
    }
}

// Draws a string with its first cursor at (x, baseline).
// Returns the x where the next character would go.
static int drawText(int x, int baseline, const char *s, const GFXfont *f,
                    uint32_t color) {
    for (; *s; s++) {
        const GFXglyph *g = getGlyph(f, *s);
        if (!g) continue;
        drawGlyph(x, baseline, f, g, color);
        x += g->xAdvance;
    }
    return x;
}

// Fills the bounding box of a string that was drawn at (x, baseline) with
// the background, which removes every pixel it drew.
static void eraseText(int x, int baseline, const char *s, const GFXfont *f) {
    int x0 = 10000, x1 = -10000, y0 = 10000, y1 = -10000;
    for (; *s; s++) {
        const GFXglyph *g = getGlyph(f, *s);
        if (!g) continue;
        if (g->width > 0) {             // a space has nothing to erase
            int gx0 = x + g->xOffset;
            int gy0 = baseline + g->yOffset;
            if (gx0 < x0)                x0 = gx0;
            if (gx0 + g->width > x1)     x1 = gx0 + g->width;
            if (gy0 < y0)                y0 = gy0;
            if (gy0 + g->height > y1)    y1 = gy0 + g->height;
        }
        x += g->xAdvance;
    }
    if (x1 > x0) tftFillRect(x0, y0, x1 - x0, y1 - y0, C_BG);
}

// "--" is drawn dim, real numbers bright.
static uint32_t valueColor(const char *s) {
    return (strcmp(s, "--") == 0) ? C_DIM : C_TEXT;
}

// Replaces a left-aligned value: erase the old text's box, draw the new text.
static void replaceValue(int x, char *old, const char *s) {
    eraseText(x, VALUE_Y, old, F_BIG);
    drawText(x, VALUE_Y, s, F_BIG, valueColor(s));
    strcpy(old, s);
}

///////////////////////////////////////////////////////////////////////////////
// Shapes
///////////////////////////////////////////////////////////////////////////////

// Filled circle of diameter d with its bounding box's top-left at (x, y).
// For each row, skip columns from the left until the pixel center is inside
// the circle; the row is symmetric, so the run is d - 2*skip wide.
// Distances are in half pixels so pixel centers are whole numbers.
static void fillCircle(int x, int y, int d, uint32_t color) {
    for (int row = 0; row < d; row++) {
        int dy = 2 * row + 1 - d;
        int skip = 0;
        while ((2 * skip + 1 - d) * (2 * skip + 1 - d) + dy * dy > d * d) skip++;
        tftFillRect(x + skip, y + row, d - 2 * skip, 1, color);
    }
}

// Outlined triangle 7 px wide and 7 px tall, standing on the baseline.
// Used for the "Δ" in "GSR Δ" (not in the font).
static void drawDelta(int x, int baseline, uint32_t color) {
    int top = baseline - 7;
    for (int r = 0; r < 6; r++) {               // left and right sides
        int half = (r + 1) / 2;
        tftDrawPixel(x + 3 - half, top + r, color);
        tftDrawPixel(x + 3 + half, top + r, color);
    }
    tftDrawHLine(x, top + 6, 7, color);         // bottom side
}

// HR and GSR column labels: live or averages (while the results show)
static const char *hrLabel(int avg)  { return avg ? "Avg HR change" : "Heart rate"; }
static const char *gsrLabel(int avg) { return avg ? "Avg GSR " : "GSR "; }   // + Δ

// Swaps the HR label to match avgMode: erase the old one, draw the new one.
static void redrawHrLabel(void) {
    eraseText(HR_X + 10, LABEL_Y, hrLabel(hrLabelAvg), F_SMALL);
    drawText(HR_X + 10, LABEL_Y, hrLabel(avgMode), F_SMALL, C_DIM);
    hrLabelAvg = avgMode;
}

// Same for the GSR label, which ends in the hand-drawn Δ (7x7 px).
static void redrawGsrLabel(void) {
    const char *old = gsrLabel(gsrLabelAvg);
    eraseText(DELTA_X + 10, LABEL_Y, old, F_SMALL);
    tftFillRect(DELTA_X + 10 + textWidth(old, F_SMALL), LABEL_Y - 7, 7, 7, C_BG);
    int x = drawText(DELTA_X + 10, LABEL_Y, gsrLabel(avgMode), F_SMALL, C_DIM);
    drawDelta(x, LABEL_Y, C_DIM);
    gsrLabelAvg = avgMode;
}

// Dotted gridline: one pixel every 3 columns, starting at X_LEFT.
static void drawGridline(int y) {
    for (int x = X_LEFT; x <= X_RIGHT; x += 3) tftDrawPixel(x, y, C_LINE);
}

///////////////////////////////////////////////////////////////////////////////
// Traces
///////////////////////////////////////////////////////////////////////////////

static void traceInit(Trace *t, int top, int bottom, uint32_t color, int perCol) {
    t->top    = top;
    t->bottom = bottom;
    t->color  = color;
    t->perCol = perCol;
    t->sum    = 0;
    t->count  = 0;
    t->x      = X_LEFT;
    t->prevY  = -1;
    drawGridline(top);
    drawGridline((top + bottom) / 2);
    drawGridline(bottom);
}

// Blanks one column of the plot and puts back its gridline dots.
static void eraseColumn(Trace *t, int x) {
    tftFillRect(x, t->top, 1, t->bottom - t->top + 1, C_BG);
    if ((x - X_LEFT) % 3 == 0) {
        tftDrawPixel(x, t->top, C_LINE);
        tftDrawPixel(x, (t->top + t->bottom) / 2, C_LINE);
        tftDrawPixel(x, t->bottom, C_LINE);
    }
}

// Adds one sample. value = 0 is the middle of the plot, value = scale is the
// top edge, -scale the bottom edge; anything beyond is cut off at the edge.
static void tracePush(Trace *t, float value, float scale) {
    // 1. Average perCol samples into one column
    t->sum += value;
    t->count++;
    if (t->count < t->perCol) return;
    value = t->sum / t->count;
    t->sum   = 0;
    t->count = 0;

    // 2. Value -> row. The trace is 2 px tall, so its top row can go down
    //    to bottom - 1 at most.
    int lowest = t->bottom - 1;
    int middle = (t->top + lowest) / 2;
    int half   = (lowest - t->top) / 2;
    if (scale < 1.0f) scale = 1.0f;                 // avoid dividing by ~0
    int y = middle - (int) (value / scale * half);  // up is a smaller row
    if (y < t->top) y = t->top;
    if (y > lowest) y = lowest;

    // 3. Erase the column GAP ahead of the cursor. One column per point keeps
    //    a GAP-wide blank strip moving in front of the trace (the columns in
    //    between were erased by the previous points).
    int ahead = t->x + GAP;
    if (ahead > X_RIGHT) ahead -= CONTENT_W;        // wrap
    eraseColumn(t, ahead);

    // 4. Connect the previous point to this one: a 2-px-wide bar from the
    //    old row to the new row (+2 makes flat parts 2 px tall). Column x+1
    //    is inside the blank strip, so drawing there is safe.
    if (t->prevY < 0) t->prevY = y;                 // very first point
    int top = (y < t->prevY) ? y : t->prevY;
    int h   = ((y < t->prevY) ? t->prevY - y : y - t->prevY) + 2;
    int w   = (t->x < X_RIGHT) ? 2 : 1;             // stay inside the plot
    tftFillRect(t->x, top, w, h, t->color);

    // 5. Move right, wrapping at the edge
    t->prevY = y;
    t->x++;
    if (t->x > X_RIGHT) t->x = X_LEFT;
}

///////////////////////////////////////////////////////////////////////////////
// Score gradient and bar
///////////////////////////////////////////////////////////////////////////////

// One 8-bit channel (selected by shift) of a + (b - a) * num / den.
static uint32_t mixChannel(uint32_t a, uint32_t b, int shift, int num, int den) {
    int ca = (a >> shift) & 0xFF;
    int cb = (b >> shift) & 0xFF;
    return (uint32_t) (ca + (cb - ca) * num / den);
}

// grad(t) with t = num / den: green -> amber over the first half,
// amber -> red over the second half.
static uint32_t gradColor(int num, int den) {
    uint32_t a, b;
    if (2 * num <= den) { a = C_GREEN; b = C_AMBER; num = 2 * num; }
    else                { a = C_AMBER; b = C_RED;   num = 2 * num - den; }
    return (mixChannel(a, b, 16, num, den) << 16)
         | (mixChannel(a, b, 8,  num, den) << 8)
         |  mixChannel(a, b, 0,  num, den);
}

// Changes the bar to show `fill` colored columns. Only the columns between
// the old and new fill are redrawn.
static void setBarFill(int fill) {
    if (fill > barFill) {
        for (int i = barFill; i < fill; i++)        // grow: gradient colors
            tftDrawVLine(BAR_X + i, BAR_Y, BAR_H, barColor[i]);
    } else if (fill < barFill) {                    // shrink: back to track
        tftFillRect(BAR_X + fill, BAR_Y, barFill - fill, BAR_H, C_TRACK);
    }
    barFill = fill;
}

// Redraws the score row. Idle, calibrating or no score yet: empty bar and "--".
// Otherwise: bar fill = 300 * score / 100 = 3 * score, percent in grad color.
// The old text is erased first because "100%" reaches over the right end of
// the bar; setBarFill then repairs those bar columns before the new text.
static void drawScore(void) {
    char     s[6];
    int      fill;
    uint32_t color;

    if (!showValues() || score < 0) {
        strcpy(s, "--");
        fill  = 0;
        color = C_DIM;
    } else {
        snprintf(s, sizeof s, "%d%%", score);
        fill  = 3 * score;
        color = gradColor(score, 100);
    }
    eraseText(X_END - textWidth(scoreText, F_SCORE), SCORE_Y, scoreText, F_SCORE);
    setBarFill(fill);
    drawText(X_END - textWidth(s, F_SCORE), SCORE_Y, s, F_SCORE, color);
    strcpy(scoreText, s);
}

///////////////////////////////////////////////////////////////////////////////
// Status (top right)
///////////////////////////////////////////////////////////////////////////////

// Redraws the status, right-aligned so it ends at X_END, with an 8 px dot
// 12 px left of the text:
//   idle         "Press Start"          dim
//   calibrating  "Calibrating · 18 s"   amber dot
//   questioning  "Question 3 · 12 s"    green ("Live" if no question number)
//   done         "Done"                 sky blue
// The · is a 2x2 square between two spaces.
static void drawStatus(void) {
    tftFillRect(statusLeft, 8, X_END + 1 - statusLeft, 18, C_BG);   // erase old

    const char *word;
    char        qWord[16];
    uint32_t    dot, color;
    switch (phase) {
        case SCREEN_CAL:  word = "Calibrating"; dot = C_AMBER; color = C_TEXT;  break;
        case SCREEN_LIVE: word = "Live";        dot = C_GREEN; color = C_GREEN; break;
        case SCREEN_DONE: word = "Done";        dot = C_SKY;   color = C_SKY;   break;
        default:          word = "Press Start"; dot = C_DIM;   color = C_DIM;   break;
    }
    if (phase == SCREEN_LIVE && question > 0) {
        snprintf(qWord, sizeof qWord, "Question %d", question);
        word = qWord;
    }

    char num[8] = "";
    int  numW   = 0;                          // " · N s" width, 0 if no countdown
    if (phaseSeconds > 0 && (phase == SCREEN_CAL || phase == SCREEN_LIVE)) {
        snprintf(num, sizeof num, " %d s", phaseSeconds);
        numW = textWidth(" ", F_LABEL) + 2 + textWidth(num, F_LABEL);
    }

    int x = X_END - (textWidth(word, F_LABEL) + numW);
    statusLeft = x - 12;
    fillCircle(x - 12, 11, 8, dot);
    x = drawText(x, STATUS_Y, word, F_LABEL, color);
    if (numW) {
        x = drawText(x, STATUS_Y, " ", F_LABEL, color);
        tftFillRect(x, STATUS_Y - 5, 2, 2, color);
        drawText(x + 2, STATUS_Y, num, F_LABEL, color);
    }
}

///////////////////////////////////////////////////////////////////////////////
// Setup
///////////////////////////////////////////////////////////////////////////////

void screenInit(void) {
    tftFillScreen(C_BG);

    // Labels and plots
    drawText(X_LEFT, STATUS_Y, "GSR", F_LABEL, C_SKY);
    drawText(X_LEFT, PPG_LABEL_Y, "PPG", F_LABEL, C_ROSE);
    traceInit(&gsrTrace, GSR_TOP, GSR_BOTTOM, C_SKY,  SCREEN_GSR_PER_COL);
    traceInit(&ppgTrace, PPG_TOP, PPG_BOTTOM, C_ROSE, SCREEN_PPG_PER_COL);

    // Dividers and column separators
    tftDrawHLine(X_LEFT, DIVIDER1_Y, CONTENT_W, C_LINE);
    tftDrawHLine(X_LEFT, DIVIDER2_Y, CONTENT_W, C_LINE);
    tftDrawVLine(164, SEP_TOP, SEP_H, C_LINE);
    tftDrawVLine(314, SEP_TOP, SEP_H, C_LINE);

    // Metric dots and labels
    fillCircle(HR_X, DOT_Y, 6, C_ROSE);
    drawText(HR_X + 10, LABEL_Y, "Heart rate", F_SMALL, C_DIM);
    fillCircle(DELTA_X, DOT_Y, 6, C_SKY);
    int x = drawText(DELTA_X + 10, LABEL_Y, "GSR ", F_SMALL, C_DIM);
    drawDelta(x, LABEL_Y, C_DIM);
    fillCircle(SCR_X, DOT_Y, 6, C_SKY);
    drawText(SCR_X + 10, LABEL_Y, "SCR events", F_SMALL, C_DIM);

    // Metric values start as "--"
    x = drawText(HR_X, VALUE_Y, hrText, F_BIG, C_DIM);
    drawText(x + 5, VALUE_Y, "bpm", F_UNIT, C_DIM);
    drawText(DELTA_X, VALUE_Y, deltaText, F_BIG, C_DIM);
    drawText(SCR_X, VALUE_Y, scrText, F_BIG, C_DIM);

    // Score row: label and empty bar
    drawText(X_LEFT, SCORE_LABEL_Y, "Response Score", F_SMALL, C_DIM);
    tftFillRect(BAR_X, BAR_Y, BAR_W, BAR_H, C_TRACK);
    barFill = 0;

    // Bar colors never change, so work them out once
    for (int i = 0; i < BAR_W; i++) barColor[i] = gradColor(i, BAR_W);

    // Status and score "--" right away, so the screen is complete
    drawStatus();
    drawScore();
    statusDirty = 0;
    scoreDirty  = 0;
}

///////////////////////////////////////////////////////////////////////////////
// Plots
///////////////////////////////////////////////////////////////////////////////
void screenPpgSample(float y, float env) {
    if (sumState != SUM_NONE) return;                // summary covers the plots
    float scale = env;
    if (scale < PPG_MIN_SCALE) scale = PPG_MIN_SCALE;
    tracePush(&ppgTrace, y, scale * 1.25f);         // 1.25x: room above the peaks
}

void screenGsrSample(int16_t filtered) {
    float x = (float) filtered;
    if (!gsrStarted) {                 // first sample: start centered on it
        gsrCenter  = x;
        gsrStarted = 1;
    }
    gsrCenter += (x - gsrCenter) * GSR_CENTER_ALPHA;   // slow running average

    float dev  = x - gsrCenter;                        // distance from center
    float adev = dev < 0 ? -dev : dev;
    gsrEnv *= GSR_ENV_DECAY;
    if (adev > gsrEnv) gsrEnv = adev;
    float scale = gsrEnv;
    if (scale < GSR_MIN_SCALE) scale = GSR_MIN_SCALE;

    if (sumState == SUM_NONE) tracePush(&gsrTrace, dev, scale * 1.25f);   // keep scaling, skip drawing
}

///////////////////////////////////////////////////////////////////////////////
// Numbers
///////////////////////////////////////////////////////////////////////////////

void screenSetHR(float hr_bpm) {
    if (phase == SCREEN_DONE) return;        // freeze numbers on the summary
    int v = (hr_bpm > 0) ? (int) (hr_bpm + 0.5f) : 0;
    if (v != hr) { hr = v; hrDirty = 1; }
}

void screenSetGsr(int16_t d, uint8_t n) {
    if (phase == SCREEN_DONE) return;        // freeze numbers on the summary
    if (d != delta)    { delta = d;    deltaDirty = 1; }
    if (n != scrCount) { scrCount = n; scrDirty = 1; }
}

void screenSetPhase(int p, int seconds_left) {
    if (seconds_left < 0) seconds_left = 0;
    if (p == phase && seconds_left == phaseSeconds) return;
    int wasShown = showValues();
    phase        = p;
    phaseSeconds = seconds_left;
    statusDirty  = 1;
    if (showValues() != wasShown) {   // GSR change and score: "--" <-> values
        scoreDirty = 1;
        deltaDirty = 1;
    }
}

void screenSetCalibrating(int seconds_left) {
    if (seconds_left > 0) screenSetPhase(SCREEN_CAL, seconds_left);
    else                  screenSetPhase(SCREEN_LIVE, 0);
}

void screenSetQuestion(int q) {
    if (q != question) { question = q; statusDirty = 1; }
}

void screenSetScore(int percent) {
    if (percent > 100) percent = 100;
    if (percent < 0)   percent = -1;
    if (percent != score) { score = percent; scoreDirty = 1; }
}

static int summaryStep(void);

void screenUpdate(uint32_t loops) {
    uint32_t slot = loops % 100;
    char s[8];

    if (summaryStep()) return;      // a summary step used this pass

    if (slot == SLOT_HR && (hrDirty || hrLabelAvg != avgMode)) {
        if (hrLabelAvg != avgMode) {
            redrawHrLabel();        // label this second, value next second
        } else {
            // "bpm" moves with the end of the number, so erase and redraw it too
            if (avgMode) {          // results: average change from rest, "+6"
                if (sum.haveHr) snprintf(s, sizeof s, "%+d", sum.hrChange);
                else            strcpy(s, "--");
            }
            else if (hr > 0) snprintf(s, sizeof s, "%d", hr);
            else             strcpy(s, "--");
            if (strcmp(s, hrText) != 0) {
                eraseText(HR_X + textWidth(hrText, F_BIG) + 5, VALUE_Y, "bpm", F_UNIT);
                replaceValue(HR_X, hrText, s);
                drawText(HR_X + textWidth(hrText, F_BIG) + 5, VALUE_Y, "bpm", F_UNIT, C_DIM);
            }
            hrDirty = 0;
        }
    }
    else if (slot == SLOT_DELTA && (deltaDirty || gsrLabelAvg != avgMode)) {
        if (gsrLabelAvg != avgMode) {
            redrawGsrLabel();       // label this second, value next second
        } else {
            if (avgMode) {          // results: average delta over questioning
                if (sum.haveGsr) snprintf(s, sizeof s, "%+d", sum.gsrAvg);
                else             strcpy(s, "--");
            }
            else if (!showValues()) strcpy(s, "--");
            else                    snprintf(s, sizeof s, "%+d", delta);   // "+123", "-40", "+0"
            if (strcmp(s, deltaText) != 0) replaceValue(DELTA_X, deltaText, s);
            deltaDirty = 0;
        }
    }
    else if (slot == SLOT_SCR && scrDirty) {
        snprintf(s, sizeof s, "%d", scrCount);
        if (strcmp(s, scrText) != 0) replaceValue(SCR_X, scrText, s);
        scrDirty = 0;
    }
    else if (slot == SLOT_STATUS && statusDirty) {
        drawStatus();
        statusDirty = 0;
    }
    else if (slot == SLOT_SCORE && scoreDirty) {
        drawScore();
        scoreDirty = 0;
    }
}

///////////////////////////////////////////////////////////////////////////////
// End-of-session results
///////////////////////////////////////////////////////////////////////////////

void screenShowSummary(const ScreenSummary *s) {
    sum      = *s;
    sumState = SUM_CLEAR_SHOW;
    sumRow   = SUM_TOP;
    sumLine  = 0;
    avgMode    = 1;                 // HR and GSR columns switch to the averages
    hrDirty    = 1;
    deltaDirty = 1;
}

void screenHideSummary(void) {
    if (avgMode) {                  // back to the live HR and GSR values
        avgMode    = 0;
        hrDirty    = 1;
        deltaDirty = 1;
    }
    if (sumState == SUM_NONE) return;
    sumState = SUM_CLEAR_HIDE;
    sumRow   = SUM_TOP;
}

// Bar and label colors for question i: warm-up dim, biggest green, rest sky.
static uint32_t resBarColor(int i) {
    if (i == 0)           return C_TRACK;
    if (i == sum.biggest) return C_GREEN;
    return C_SKY;
}
static uint32_t resTextColor(int i) {
    if (i == 0)           return C_DIM;
    if (i == sum.biggest) return C_GREEN;
    return C_TEXT;
}

// Center column of question i's slot
static int resCenter(int i) {
    return X_LEFT + i * RES_SLOT_W + RES_SLOT_W / 2;
}

// Bar height in pixels for a percent (at least 1 px if it is not 0)
static int resBarHeight(int pct) {
    int a = pct < 0 ? -pct : pct;
    int h = a * RES_H / resRange;
    if (h == 0 && a > 0) h = 1;
    return h;
}

// Works out the scale so the biggest rise reaches RES_TOP and the biggest
// drop reaches RES_BOTTOM, with the zero line in between. With no drops the
// zero line is at the bottom, so the tallest bar uses the whole height.
static void resLayout(void) {
    int maxUp = 0, maxDown = 0;
    for (int i = 0; i < SCREEN_NUM_Q; i++) {
        if (!sum.valid[i]) continue;
        if ( sum.pct[i] > maxUp)   maxUp   =  sum.pct[i];
        if (-sum.pct[i] > maxDown) maxDown = -sum.pct[i];
    }
    resRange = maxUp + maxDown;
    if (resRange == 0) resRange = 1;                 // every bar is 0: avoid / 0
    resZeroY = RES_TOP + RES_H * maxUp / resRange;
}

// Draws piece `chunk` (0..RES_CHUNKS-1) of question i's bar. Rises go up from
// the row above the zero line, drops go down from the row below it.
static void resBarChunk(int i, int chunk) {
    if (!sum.valid[i]) return;
    int h = resBarHeight(sum.pct[i]);
    if (h == 0) return;
    int y0   = (sum.pct[i] > 0) ? resZeroY - h : resZeroY + 1;   // top row of the bar
    int rows = (h + RES_CHUNKS - 1) / RES_CHUNKS;                 // rows per piece
    int y    = y0 + chunk * rows;
    if (y >= y0 + h) return;
    if (y + rows > y0 + h) rows = y0 + h - y;
    int x = resCenter(i) - RES_BAR_W / 2;
    tftFillRect(x, y, RES_BAR_W, rows, resBarColor(i));
}

// Draws question i's value ("+19%", above a rise, below a drop) and its name
// ("Q1 warm-up", "Q2", ...) under the bar area.
static void resLabels(int i) {
    char v[16];
    int  y;
    if (!sum.valid[i]) {
        strcpy(v, "--");
        y = resZeroY - 4;
    } else {
        int h = resBarHeight(sum.pct[i]);
        if (sum.pct[i] == 0) strcpy(v, "0%");
        else                 snprintf(v, sizeof v, "%+d%%", sum.pct[i]);
        if (sum.pct[i] >= 0) y = resZeroY - h - 4;          // just above the bar
        else                 y = resZeroY + 1 + h + 13;     // just below the bar
    }
    drawText(resCenter(i) - textWidth(v, F_SMALL) / 2, y, v, F_SMALL,
             sum.valid[i] ? resTextColor(i) : C_DIM);

    char name[16];
    if (i == 0) strcpy(name, "Q1 warm-up");
    else        snprintf(name, sizeof name, "Q%d", i + 1);
    drawText(resCenter(i) - textWidth(name, F_SMALL) / 2, RES_LABEL_Y, name, F_SMALL,
             resTextColor(i));
}

// Does drawing step n of the results. Returns 0 once every step is done.
//   0       title and verdict
//   1       scale and zero line
//   2 + ..  for each question: RES_CHUNKS bar pieces, then its labels
static int summaryLine(int n) {
    if (n == 0) {
        drawText(X_LEFT, RES_TITLE_Y, "Responses by question", F_LABEL, C_TEXT);
        char t[24];
        uint32_t c;
        if (sum.biggest >= 1) {
            snprintf(t, sizeof t, "Biggest: Q%d", sum.biggest + 1);
            c = C_GREEN;
        } else if (sum.biggest == -1) {
            strcpy(t, "Too close");
            c = C_AMBER;
        } else {
            strcpy(t, "No response");
            c = C_DIM;
        }
        drawText(X_END - textWidth(t, F_LABEL), RES_TITLE_Y, t, F_LABEL, c);
        return 1;
    }
    if (n == 1) {
        resLayout();
        tftDrawHLine(X_LEFT, resZeroY, CONTENT_W, C_LINE);
        return 1;
    }
    n -= 2;
    int i    = n / RES_PARTS;
    int part = n % RES_PARTS;
    if (i >= SCREEN_NUM_Q) return 0;                  // all done
    if (part < RES_CHUNKS) resBarChunk(i, part);
    else                   resLabels(i);
    return 1;
}

// Does one step of drawing or erasing the summary.
//    -- return: 1 if it used this pass (screenUpdate then skips its own redraw)
static int summaryStep(void) {
    switch (sumState) {
        case SUM_CLEAR_SHOW:
        case SUM_CLEAR_HIDE: {
            int rows = SUM_BOTTOM + 1 - sumRow;
            if (rows > SUM_ROWS_STEP) rows = SUM_ROWS_STEP;
            tftFillRect(X_LEFT, sumRow, CONTENT_W, rows, C_BG);
            sumRow += rows;
            if (sumRow > SUM_BOTTOM) {
                if (sumState == SUM_CLEAR_SHOW) {
                    sumState = SUM_DRAW;
                } else {                    // erased: put the plots back
                    drawText(X_LEFT, PPG_LABEL_Y, "PPG", F_LABEL, C_ROSE);
                    traceInit(&gsrTrace, GSR_TOP, GSR_BOTTOM, C_SKY,  SCREEN_GSR_PER_COL);
                    traceInit(&ppgTrace, PPG_TOP, PPG_BOTTOM, C_ROSE, SCREEN_PPG_PER_COL);
                    sumState = SUM_NONE;
                }
            }
            return 1;
        }
        case SUM_DRAW:
            if (!summaryLine(sumLine++)) sumState = SUM_SHOWN;
            return 1;
        default:                            // SUM_NONE or SUM_SHOWN
            return 0;
    }
}
