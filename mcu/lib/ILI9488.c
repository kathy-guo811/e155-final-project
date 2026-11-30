// ILI9488.c
// Ishita Raje
// iraje@hmc.edu
// 11/29/2026
//
// Driver for the 3.5" 480x320 ILI9488 TFT over SPI3. See ILI9488.h for wiring.
//
// How a transfer works:
//   CS low for the whole transfer.
//   DC low  -> the byte is a command.
//   DC high -> the bytes are parameters or pixel data.
//   DC may only change after the previous byte is fully sent (spi3Finish).
//   Each pixel is 3 bytes (R, G, B) because 4-line SPI uses 18-bit color.

#include "ILI9488.h"
#include "STM32L432KC_GPIO.h"
#include "STM32L432KC_SPI.h"

// 5x7 font for ' ' (0x20) to 'Z' (0x5A). One byte per row, top row first.
// Bit 4 is the leftmost pixel, bit 0 the rightmost.
static const uint8_t font5x7[59][7] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // ' '
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},  // '!'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '"'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '#'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '$'
    {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03},  // '%'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '&'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // "'"
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02},  // '('
    {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08},  // ')'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '*'
    {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00},  // '+'
    {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08},  // ','
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},  // '-'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},  // '.'
    {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00},  // '/'
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},  // '0'
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // '1'
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  // '2'
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},  // '3'
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // '4'
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // '5'
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // '6'
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // '7'
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // '8'
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},  // '9'
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},  // ':'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // ';'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '<'
    {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00},  // '='
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '>'
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},  // '?'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '@'
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // 'A'
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},  // 'B'
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},  // 'C'
    {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},  // 'D'
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},  // 'E'
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},  // 'F'
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},  // 'G'
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // 'H'
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 'I'
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},  // 'J'
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},  // 'K'
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},  // 'L'
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},  // 'M'
    {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},  // 'N'
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // 'O'
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},  // 'P'
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},  // 'Q'
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},  // 'R'
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},  // 'S'
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},  // 'T'
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // 'U'
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},  // 'V'
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A},  // 'W'
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},  // 'X'
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},  // 'Y'
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},  // 'Z'
};

///////////////////////////////////////////////////////////////////////////////
// Delay (TIM16)
///////////////////////////////////////////////////////////////////////////////

// TIM16 counts at 10 kHz (0.1 ms per tick). Using our own prescaler because
// 80 MHz / 1 kHz = 80,000 does not fit in the 16-bit PSC register.
static void tftDelayMs(uint32_t ms) {
    TIM16->CR1 &= ~TIM_CR1_CEN;
    TIM16->PSC  = (SystemCoreClock / 10000) - 1;   // 7999 at 80 MHz
    TIM16->ARR  = ms * 10 - 1;                     // works up to 6553 ms
    TIM16->CNT  = 0;
    TIM16->EGR |= TIM_EGR_UG;                      // load PSC/ARR now
    TIM16->SR  &= ~TIM_SR_UIF;
    TIM16->CR1 |= TIM_CR1_CEN;
    while (!(TIM16->SR & TIM_SR_UIF));
    TIM16->CR1 &= ~TIM_CR1_CEN;
}

///////////////////////////////////////////////////////////////////////////////
// Low-level transfers
///////////////////////////////////////////////////////////////////////////////

// Sends a command in the middle of a transfer (CS already low).
// Leaves DC high so the bytes after it are parameters/data.
static void sendCommand(uint8_t cmd) {
    spi3Finish();                       // previous byte done before DC changes
    digitalWrite(TFT_DC_PIN, PIO_LOW);
    spi3Write(cmd);
    spi3Finish();
    digitalWrite(TFT_DC_PIN, PIO_HIGH);
}

void tftCommand(uint8_t cmd) {
    digitalWrite(TFT_CS_PIN, PIO_LOW);
    sendCommand(cmd);
    digitalWrite(TFT_CS_PIN, PIO_HIGH);
}

void tftData(uint8_t data) {
    digitalWrite(TFT_CS_PIN, PIO_LOW);
    digitalWrite(TFT_DC_PIN, PIO_HIGH);
    spi3Write(data);
    spi3Finish();
    digitalWrite(TFT_CS_PIN, PIO_HIGH);
}

// Starts a transfer that writes pixels into the box (x0, y0) to (x1, y1),
// left to right, top to bottom. Call sendPixel for each pixel, then endPixels.
static void beginPixels(int x0, int y0, int x1, int y1) {
    digitalWrite(TFT_CS_PIN, PIO_LOW);

    sendCommand(TFT_CASET);             // columns x0..x1
    spi3Write(x0 >> 8);
    spi3Write(x0 & 0xFF);
    spi3Write(x1 >> 8);
    spi3Write(x1 & 0xFF);

    sendCommand(TFT_PASET);             // rows y0..y1
    spi3Write(y0 >> 8);
    spi3Write(y0 & 0xFF);
    spi3Write(y1 >> 8);
    spi3Write(y1 & 0xFF);

    sendCommand(TFT_RAMWR);             // everything after this is pixels
}

static void sendPixel(uint32_t color) {
    spi3Write((color >> 16) & 0xFF);    // R
    spi3Write((color >> 8) & 0xFF);     // G
    spi3Write(color & 0xFF);            // B
}

static void endPixels(void) {
    spi3Finish();                       // last pixel fully sent
    digitalWrite(TFT_CS_PIN, PIO_HIGH);
}

///////////////////////////////////////////////////////////////////////////////
// Setup
///////////////////////////////////////////////////////////////////////////////

void tftInit(void) {
    gpioEnable(GPIO_PORT_B);
    RCC->APB2ENR |= RCC_APB2ENR_TIM16EN;

    pinMode(TFT_CS_PIN, GPIO_OUTPUT);
    pinMode(TFT_DC_PIN, GPIO_OUTPUT);
    pinMode(TFT_RST_PIN, GPIO_OUTPUT);
    digitalWrite(TFT_CS_PIN, PIO_HIGH);   // not selected
    digitalWrite(TFT_DC_PIN, PIO_HIGH);
    digitalWrite(TFT_RST_PIN, PIO_HIGH);

    initSPI3(TFT_SPI_BR, 0, 0);           // mode 0, 10 MHz

    // Hardware reset: low for 10 ms, then wait 120 ms before any command
    digitalWrite(TFT_RST_PIN, PIO_LOW);
    tftDelayMs(10);
    digitalWrite(TFT_RST_PIN, PIO_HIGH);
    tftDelayMs(120);

    tftCommand(TFT_SLPOUT);               // wake up; needs 120 ms to settle
    tftDelayMs(120);

    tftCommand(TFT_PIXFMT);               // 18 bits per pixel (only mode that works over SPI)
    tftData(0x66);

    tftCommand(TFT_MADCTL_CMD);           // landscape, BGR
    tftData(TFT_MADCTL);

    tftCommand(TFT_DISPON);               // display on
    tftDelayMs(20);
}

///////////////////////////////////////////////////////////////////////////////
// Drawing
///////////////////////////////////////////////////////////////////////////////

void tftFillRect(int x, int y, int w, int h, uint32_t color) {
    // cut off the parts that are off the screen
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > TFT_WIDTH)  w = TFT_WIDTH - x;
    if (y + h > TFT_HEIGHT) h = TFT_HEIGHT - y;
    if (w <= 0 || h <= 0) return;

    beginPixels(x, y, x + w - 1, y + h - 1);
    uint32_t n = (uint32_t) w * h;
    for (uint32_t i = 0; i < n; i++) {
        sendPixel(color);
    }
    endPixels();
}

void tftFillScreen(uint32_t color) {
    tftFillRect(0, 0, TFT_WIDTH, TFT_HEIGHT, color);
}

void tftDrawPixel(int x, int y, uint32_t color) {
    tftFillRect(x, y, 1, 1, color);
}

void tftDrawHLine(int x, int y, int w, uint32_t color) {
    tftFillRect(x, y, w, 1, color);
}

void tftDrawVLine(int x, int y, int h, uint32_t color) {
    tftFillRect(x, y, 1, h, color);
}

void tftDrawRect(int x, int y, int w, int h, uint32_t color) {
    tftDrawHLine(x, y, w, color);              // top
    tftDrawHLine(x, y + h - 1, w, color);      // bottom
    tftDrawVLine(x, y, h, color);              // left
    tftDrawVLine(x + w - 1, y, h, color);      // right
}

void tftDrawChar(int x, int y, char c, uint32_t fg, uint32_t bg, int scale) {
    int w = FONT_W * scale;
    int h = FONT_H * scale;
    if (x < 0 || y < 0 || x + w > TFT_WIDTH || y + h > TFT_HEIGHT) return;  // must fit

    if (c >= 'a' && c <= 'z') c = c - 'a' + 'A';   // no lowercase in the font
    if (c < ' ' || c > 'Z') c = ' ';
    int index = c - ' ';

    // Send the whole cell (letter and background) in one transfer
    beginPixels(x, y, x + w - 1, y + h - 1);
    for (int row = 0; row < FONT_H; row++) {
        uint8_t bits = 0;
        if (row < 7) bits = font5x7[index][row];   // row 7 is the gap below
        for (int sy = 0; sy < scale; sy++) {        // repeat each row scale times
            for (int col = 0; col < FONT_W; col++) {
                int on = 0;
                if (col < 5) on = (bits >> (4 - col)) & 1;   // col 5 is the gap
                for (int sx = 0; sx < scale; sx++) {    // repeat each column scale times
                    if (on) sendPixel(fg);
                    else    sendPixel(bg);
                }
            }
        }
    }
    endPixels();
}

void tftDrawString(int x, int y, const char *s, uint32_t fg, uint32_t bg, int scale) {
    while (*s) {
        if (x + FONT_W * scale > TFT_WIDTH) return;   // ran off the right edge
        tftDrawChar(x, y, *s, fg, bg, scale);
        x += FONT_W * scale;
        s++;
    }
}

///////////////////////////////////////////////////////////////////////////////
// 3A test screen
///////////////////////////////////////////////////////////////////////////////

// Layout (matches the 3B plan):
//   y   0- 25  title + R/G/B color check
//   y  30-109  plot region 1 (GSR), 480 x 80
//   y 116-195  plot region 2 (PPG), 480 x 80
//   y 204-253  three number boxes
//   y 262-299  score bar
//   y 306-313  footer
void tftTestScreen(void) {
    tftFillScreen(BLACK);

    // Title
    tftDrawString(8, 6, "POLYGRAPH TFT TEST", WHITE, BLACK, 2);

    // Color check: if the R box is blue, flip the BGR bit in TFT_MADCTL
    tftFillRect(384, 4, 28, 20, RED);
    tftDrawChar(392, 6, 'R', BLACK, RED, 2);
    tftFillRect(416, 4, 28, 20, GREEN);
    tftDrawChar(424, 6, 'G', BLACK, GREEN, 2);
    tftFillRect(448, 4, 28, 20, BLUE);
    tftDrawChar(456, 6, 'B', WHITE, BLUE, 2);

    // Plot region 1 with a triangle wave drawn pixel by pixel
    tftDrawRect(0, 30, 480, 80, GRAY);
    tftDrawString(4, 33, "GSR", YELLOW, BLACK, 1);
    for (int x = 1; x < 479; x++) {
        int t = x % 120;                     // 0..119
        if (t > 60) t = 120 - t;             // 0..60..0
        int y = 100 - t;                     // 40..100, inside the box
        tftDrawPixel(x, y, YELLOW);
        tftDrawPixel(x, y + 1, YELLOW);      // 2 pixels thick
    }

    // Plot region 2 with a sawtooth "pulse"
    tftDrawRect(0, 116, 480, 80, GRAY);
    tftDrawString(4, 119, "PPG", CYAN, BLACK, 1);
    int prev = 185;
    for (int x = 1; x < 479; x++) {
        int t = x % 80;                      // 0..79
        int y;
        if (t < 10) y = 185 - t * 5;         // fast rise: 185 -> 140
        else        y = 140 + (t - 10) * 45 / 70;   // slow fall back to 185
        // vertical line from the previous point so steep parts have no gaps
        if (y < prev) tftDrawVLine(x, y, prev - y + 2, CYAN);
        else          tftDrawVLine(x, prev, y - prev + 2, CYAN);
        prev = y;
    }

    // Number boxes
    tftDrawRect(8, 204, 150, 50, GRAY);
    tftDrawString(14, 208, "HEART RATE", GRAY, BLACK, 1);
    tftDrawString(14, 222, "72 BPM", WHITE, BLACK, 3);

    tftDrawRect(165, 204, 150, 50, GRAY);
    tftDrawString(171, 208, "GSR DELTA", GRAY, BLACK, 1);
    tftDrawString(171, 222, "+123", WHITE, BLACK, 3);

    tftDrawRect(322, 204, 150, 50, GRAY);
    tftDrawString(328, 208, "SCR COUNT", GRAY, BLACK, 1);
    tftDrawString(328, 222, "3", WHITE, BLACK, 3);

    // Score bar, 60% full
    tftDrawString(8, 272, "SCORE", WHITE, BLACK, 2);
    tftDrawRect(80, 266, 392, 28, WHITE);
    tftFillRect(82, 268, 388 * 60 / 100, 24, GREEN);
    tftDrawString(84 + 388 * 60 / 100, 272, "60%", WHITE, BLACK, 2);

    // Footer
    tftDrawString(8, 306, "STATIC TEST - NO LIVE DATA", DARKGRAY, BLACK, 1);
}
