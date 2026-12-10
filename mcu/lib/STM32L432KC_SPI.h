// STM32L432KC_SPI.h
// Ishita Raje
// iraje@hmc.edu
// 10/30/2026

#ifndef STM32L4_SPI_H
#define STM32L4_SPI_H

#include <stdint.h>
#include <stm32l432xx.h>

///////////////////////////////////////////////////////////////////////////////
// Function prototypes
///////////////////////////////////////////////////////////////////////////////

/* Enables the SPI peripheral and initializes its clock speed (baud rate), polarity, and phase.
 *    -- br: (0b000 - 0b111). The SPI clk will be the master clock / 2^(BR+1).
 *    -- cpol: clock polarity (0: inactive state is logical 0, 1: inactive state is logical 1).
 *    -- cpha: clock phase (0: data captured on leading edge of clk and changed on next edge, 
 *          1: data changed on leading edge of clk and captured on next edge)
 * Refer to the datasheet for more low-level details. */ 
void initSPI(int br, int cpol, int cpha);

/* Transmits a character (1 byte) over SPI and returns the received character.
 *    -- send: the character to send over SPI
 *    -- return: the character received over SPI */
uint8_t spiSendReceive(uint8_t send);

/* Same as initSPI, but for SPI3 on PB3 (SCK) and PB5 (MOSI), AF6. No MISO.
 * Used by the TFT display (ILI9488.c). */
void initSPI3(int br, int cpol, int cpha);

/* Queues one byte on SPI3 without waiting for it to finish. Use spi3Finish
 * before raising CS. Does not read MISO, so it can stream pixels quickly. */
void spi3Write(uint8_t send);

/* Waits until SPI3 is done sending, then empties the receive FIFO. */
void spi3Finish(void);

#endif
