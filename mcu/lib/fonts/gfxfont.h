// gfxfont.h
// Ishita Raje
// iraje@hmc.edu
// 12/2/2026
//
// Font structures used by the font files in this folder. Same layout as
// Adafruit_GFX's gfxfont.h, so fontconvert output can be used unchanged.
//
// Fonts: Fira Sans (SIL Open Font License), converted with Adafruit's
// fontconvert with DPI changed to 72, so the size in the name is the em
// size in pixels. 1-bit, no anti-aliasing:
//   ./fontconvert FiraSans-SemiBold.ttf 12  32 122  (' '..'z')  F_LABEL
//   ./fontconvert FiraSans-Medium.ttf   11  32 122  (' '..'z')  F_SMALL
//   ./fontconvert FiraSans-Medium.ttf   14  98 112  ('b'..'p')  F_UNIT
//   ./fontconvert FiraSans-SemiBold.ttf 28  37  57  ('%'..'9')  F_SCORE
//   ./fontconvert FiraSans-SemiBold.ttf 36  43  57  ('+'..'9')  F_BIG
//
// How a glyph is stored: its pixels are one long string of bits, row by row,
// top row first, most significant bit first. A row is `width` bits long and
// does NOT start on a new byte. 1 = draw the pixel, 0 = leave it alone.
// The top-left pixel of the glyph goes at (cursorX + xOffset, baseline + yOffset).

#ifndef GFXFONT_H
#define GFXFONT_H

#include <stdint.h>

#define PROGMEM            // AVR keyword in fontconvert output; not needed on ARM

typedef struct {
    uint16_t bitmapOffset; // index of the glyph's first byte in bitmap[]
    uint8_t  width;        // glyph size in pixels
    uint8_t  height;
    uint8_t  xAdvance;     // how far the cursor moves right after this glyph
    int8_t   xOffset;      // from the cursor to the glyph's left edge
    int8_t   yOffset;      // from the baseline to the glyph's top edge (negative = above)
} GFXglyph;

typedef struct {
    uint8_t  *bitmap;      // all glyph bitmaps, one after another
    GFXglyph *glyph;       // one entry per character, from first to last
    uint16_t first;        // first character in the font
    uint16_t last;         // last character in the font
    uint8_t  yAdvance;     // line spacing (not used here)
} GFXfont;

#endif
