// FPGA_FRAME.h
// Kathy Guo
// 11/16/2026
// MCU side of the FPGA to MCU link (task 1E). Every 10 ms the STM32 reads one 16-byte frame from the FPGA over SPI1 (it sends dummy bytes on MOSI).


#ifndef FPGA_FRAME_H
#define FPGA_FRAME_H

#include <stdint.h>
#include <stm32l432xx.h>

// Constants

#define FRAME_LEN           16
#define FRAME_HEADER        0b10100101

#define STATUS_NEW_SAMPLE   (1 << 0)
#define STATUS_SCR_ACTIVE   (1 << 1)

#define FPGA_CS_PIN         PA11
#define FPGA_SPI_BR         0b101   // SCLK = 80 MHz / 2^(5+1) = 1.25 MHz

// parseFPGAFrame() return codes
#define FRAME_OK            0
#define FRAME_BAD_HEADER    1
#define FRAME_BAD_CHECKSUM  2

//Types

typedef struct {
    uint8_t  seq;
    int16_t  raw;
    int16_t  filtered;
    int16_t  baseline;
    int16_t  delta;
    uint8_t  status;
    uint8_t  scr_count;
    uint16_t scr_amp;
} GsrFrame;

// Functions

/* Sets up SPI1 in mode 0 at 1.25 MHz and the CS pin (idle high).
 * Call after configureClock() and gpioEnable() for ports A and B. */
void initFPGALink(void);

/* Reads one 16-byte frame from the FPGA into buf (byte 0 = header). */
void readFPGAFrame(uint8_t buf[FRAME_LEN]);

/* Checks header and checksum, then unpacks buf into *f.
 * Returns FRAME_OK, FRAME_BAD_HEADER or FRAME_BAD_CHECKSUM.
 * *f is only filled in when the frame is OK. */
int parseFPGAFrame(const uint8_t buf[FRAME_LEN], GsrFrame *f);

/* Starts TIM2 so that waitFramePeriod() returns once every period_ms. */
void initFrameTimer(uint32_t period_ms);

/* Blocks until the next frame period starts (polls TIM2's update flag). */
void waitFramePeriod(void);

#endif
