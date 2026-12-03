// SCREEN.c
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026
//
// The polygraph screen (task 3B). See SCREEN.h for the layout.

#include "SCREEN.h"
#include "ILI9488.h"
#include "PLOT.h"

#define GSR_PLOT_Y     30
#define PPG_PLOT_Y     116
#define BOX_Y          204
#define BOX_H          50
#define VALUE_SCALE    3        // HR and SCR count: 18 x 24 pixels per character
#define DELTA_SCALE    2        // delta has 6 characters, so smaller (12 x 16) to keep
                                // each redraw under ~3 ms at 10 MHz

// GSR plot scaling (ADC codes). The plot is centered on a slow running
// average of the signal, and scaled to the biggest recent swing.
#define GSR_CENTER_ALPHA  (1.0f / 256)   // running average, about 8 s at 32 Hz
#define GSR_ENV_DECAY     0.995f         // per sample, about 6 s at 32 Hz
#define GSR_MIN_SCALE     50.0f          // codes; small noise is not blown up

// PPG plot: same minimum as the beat threshold in PPG_PROC.h
#define PPG_MIN_SCALE     30.0f

// Redraw slots: each number may redraw once per 100 passes (1 s), and they
// are spread out (pass 0, 33, 66) so two never land in the same pass.
#define SLOT_HR      0
#define SLOT_DELTA   33
#define SLOT_SCR     66
#define SLOT_STATE   90

static Plot gsrPlot;
static Plot ppgPlot;

static int   gsrStarted = 0;
static float gsrCenter  = 0;
static float gsrEnv     = 0;

// Values to show, and whether they changed since the last redraw
static int     hr = 0;           static int hrDirty = 1;
static int16_t delta = 0;        static int deltaDirty = 1;
static uint8_t scrCount = 0;     static int scrDirty = 1;
static int     calibrating = 1;  static int stateDirty = 1;

///////////////////////////////////////////////////////////////////////////////
// Helpers
///////////////////////////////////////////////////////////////////////////////

// Writes n right-aligned into a string of exactly `width` characters,
// padded with spaces (so old digits get covered). Adds a '+' if plus = 1
// and n > 0. Shows '#' characters if the number does not fit.
static void intToText(int n, int width, int plus, char *out) {
    char digits[12];
    int  len = 0;
    int  neg = n < 0;
    unsigned int u = neg ? -n : n;

    do {                                   // digits come out backwards
        digits[len++] = '0' + (u % 10);
        u /= 10;
    } while (u > 0);
    if (neg)               digits[len++] = '-';
    else if (plus && n > 0) digits[len++] = '+';

    if (len > width) {                     // does not fit
        for (int i = 0; i < width; i++) out[i] = '#';
    } else {
        int pad = width - len;
        for (int i = 0; i < pad; i++) out[i] = ' ';
        for (int i = 0; i < len; i++) out[pad + i] = digits[len - 1 - i];
    }
    out[width] = '\0';
}

static void drawBox(int x, const char *label) {
    tftDrawRect(x, BOX_Y, 150, BOX_H, GRAY);
    tftDrawString(x + 6, BOX_Y + 4, label, GRAY, BLACK, 1);
}

///////////////////////////////////////////////////////////////////////////////
// Setup
///////////////////////////////////////////////////////////////////////////////

void screenInit(void) {
    tftFillScreen(BLACK);
    tftDrawString(8, 6, "POLYGRAPH", WHITE, BLACK, 2);

    plotInit(&gsrPlot, GSR_PLOT_Y, "GSR", YELLOW);
    plotInit(&ppgPlot, PPG_PLOT_Y, "PPG", CYAN);

    drawBox(8,   "HEART RATE");
    drawBox(165, "GSR DELTA");
    drawBox(322, "SCR COUNT");
    tftDrawString(8 + 6 + 3 * 18 + 6, BOX_Y + 30, "BPM", GRAY, BLACK, 1);
}

///////////////////////////////////////////////////////////////////////////////
// Plots
///////////////////////////////////////////////////////////////////////////////

void screenPpgSample(float y, float env) {
    float scale = env;
    if (scale < PPG_MIN_SCALE) scale = PPG_MIN_SCALE;
    plotAddSample(&ppgPlot, y, scale * 1.25f);   // 1.25x: room above the peaks
}

void screenGsrSample(int16_t filtered, int scr_active) {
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

    gsrPlot.color = scr_active ? RED : YELLOW;         // red during an SCR
    plotAddSample(&gsrPlot, dev, scale * 1.25f);
}

///////////////////////////////////////////////////////////////////////////////
// Numbers
///////////////////////////////////////////////////////////////////////////////

void screenSetHR(float hr_bpm) {
    int v = (hr_bpm > 0) ? (int) (hr_bpm + 0.5f) : 0;
    if (v != hr) { hr = v; hrDirty = 1; }
}

void screenSetGsr(int16_t d, uint8_t n) {
    if (d != delta)    { delta = d;    deltaDirty = 1; }
    if (n != scrCount) { scrCount = n; scrDirty = 1; }
}

void screenSetCalibrating(int c) {
    if (c != calibrating) {
        calibrating = c;
        stateDirty = 1;
        deltaDirty = 1;      // delta switches between "CAL" and a number
    }
}

void screenUpdate(uint32_t loops) {
    uint32_t slot = loops % 100;
    char text[8];

    if (slot == SLOT_HR && hrDirty) {
        if (hr > 0) intToText(hr, 3, 0, text);
        else        { text[0] = ' '; text[1] = '-'; text[2] = '-'; text[3] = '\0'; }
        tftDrawString(14, BOX_Y + 18, text, WHITE, BLACK, VALUE_SCALE);
        hrDirty = 0;
    }
    else if (slot == SLOT_DELTA && deltaDirty) {
        if (calibrating) {
            tftDrawString(171, BOX_Y + 22, "   CAL", GRAY, BLACK, DELTA_SCALE);
        } else {
            intToText(delta, 6, 1, text);
            tftDrawString(171, BOX_Y + 22, text, WHITE, BLACK, DELTA_SCALE);
        }
        deltaDirty = 0;
    }
    else if (slot == SLOT_SCR && scrDirty) {
        intToText(scrCount, 3, 0, text);
        tftDrawString(328, BOX_Y + 18, text, WHITE, BLACK, VALUE_SCALE);
        scrDirty = 0;
    }
    else if (slot == SLOT_STATE && stateDirty) {
        if (calibrating) tftDrawString(380, 6, "  CAL", YELLOW, BLACK, 2);
        else             tftDrawString(380, 6, " LIVE", GREEN, BLACK, 2);
        stateDirty = 0;
    }
}
