// ILI9488.h
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026
//
// Driver for the 3.5" 480x320 ILI9488 TFT over SPI3 (4-line SPI, 18-bit color).
//
// Wiring (Nucleo-L432KC):
//   PB3  SPI3 SCK   -> TFT SCK         (D13)
//   PB5  SPI3 MOSI  -> TFT SDI(MOSI)   (D11)
//   PB0  GPIO       -> TFT CS          (D3)
//   PB1  GPIO       -> TFT DC/RS       (D6)
//   PB4  GPIO       -> TFT RESET       (D12)
//   3.3 V           -> TFT VCC and LED (backlight)
//   GND             -> TFT GND
//   TFT SDO(MISO), T_* (touch) and SD_* are not connected.
//
// SPI3: mode 0, 8-bit, MSB first, 80 MHz / 8 = 10 MHz.
// Uses TIM16 for the startup delays.
//
// Coordinates: landscape, x = 0..479 left to right, y = 0..319 top to bottom.
// Colors are 0xRRGGBB. The display keeps the top 6 bits of each byte.

#ifndef ILI9488_H
#define ILI9488_H

#include <stdint.h>
#include <stm32l432xx.h>

#define TFT_CS_PIN     PB0
#define TFT_DC_PIN     PB1
#define TFT_RST_PIN    PB4
#define TFT_SPI_BR     0b010    // SCK = 80 MHz / 2^(2+1) = 10 MHz

#define TFT_WIDTH      480
#define TFT_HEIGHT     320

// 0x36 Memory Access Control. 0x28 = landscape (MV) + BGR order.
// Screen mirrored left/right: flip 0x40 (MX). Upside down: flip 0x80 (MY).
// Red and blue swapped: flip 0x08 (BGR).
#define TFT_MADCTL     0x28

// ILI9488 commands
#define TFT_SLPOUT     0x11
#define TFT_DISPON     0x29
#define TFT_CASET      0x2A     // column address set
#define TFT_PASET      0x2B     // page (row) address set
#define TFT_RAMWR      0x2C     // memory write
#define TFT_MADCTL_CMD 0x36
#define TFT_PIXFMT     0x3A

// Colors (0xRRGGBB)
#define BLACK    0x000000
#define WHITE    0xFFFFFF
#define RED      0xFF0000
#define GREEN    0x00FF00
#define BLUE     0x0000FF
#define YELLOW   0xFFFF00
#define CYAN     0x00FFFF
#define MAGENTA  0xFF00FF
#define GRAY     0x808080
#define DARKGRAY 0x303030

// Font: 5x7 pixels, drawn in a 6x8 cell (1 pixel gap on the right and bottom).
#define FONT_W   6
#define FONT_H   8

///////////////////////////////////////////////////////////////////////////////
// Function prototypes
///////////////////////////////////////////////////////////////////////////////

/* Sets up the pins, SPI3 and TIM16, resets the display and turns it on.
 * Takes about 250 ms. Leaves whatever was in display memory on screen. */
void tftInit(void);

/* Sends a command byte (DC low). */
void tftCommand(uint8_t cmd);

/* Sends a data/parameter byte (DC high). */
void tftData(uint8_t data);

/* Fills a w x h rectangle with its top-left corner at (x, y).
 * Anything off the screen is cut off. */
void tftFillRect(int x, int y, int w, int h, uint32_t color);

/* Fills the whole screen (about 0.4 s at 10 MHz). */
void tftFillScreen(uint32_t color);

/* Sets one pixel. */
void tftDrawPixel(int x, int y, uint32_t color);

/* 1-pixel outline of a rectangle. */
void tftDrawRect(int x, int y, int w, int h, uint32_t color);

/* Horizontal and vertical lines. */
void tftDrawHLine(int x, int y, int w, uint32_t color);
void tftDrawVLine(int x, int y, int h, uint32_t color);

/* Draws one character with its top-left corner at (x, y). scale = 1 gives a
 * 6x8 cell, scale = 2 gives 12x16, and so on. Lowercase is drawn as uppercase.
 * Characters outside ' '..'Z' are drawn as a space. */
void tftDrawChar(int x, int y, char c, uint32_t fg, uint32_t bg, int scale);

/* Draws a string starting at (x, y). Each character is FONT_W * scale wide. */
void tftDrawString(int x, int y, const char *s, uint32_t fg, uint32_t bg, int scale);

/* Static test screen for 3A: color bars, the 3B layout boxes and some text. */
void tftTestScreen(void);

#endif
