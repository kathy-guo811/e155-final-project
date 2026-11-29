// MAX30102.c
// Ishita Raje
// iraje@hmc.edu
// 11/10/2026

#include "MAX30102.h"
#include "STM32L432KC_I2C.h"

// Returns the PART_ID register (should be 0x15), or -1 if the sensor did not respond
int readPartID(void) {
    uint8_t id;
    if (i2cReadRegs(MAX30102_ADDR, PART_ID, &id, 1)) return -1;
    return id;
}

// Resets the sensor and sets SpO2 mode (red + IR), 100 samples/s, 18-bit.
// Returns 0 if successful, -1 if the sensor did not respond.
int initMAX30102(void) {
    uint8_t mode;

    if (i2cWriteReg(MAX30102_ADDR, MODE_CONFIG, 0x40)) return -1; // RESET bit
    do {
        if (i2cReadRegs(MAX30102_ADDR, MODE_CONFIG, &mode, 1)) return -1;
    } while (mode & 0x40); // RESET bit clears itself when done

    // no averaging (000), FIFO rollover on (1), almost-full = 0 (0000)
    if (i2cWriteReg(MAX30102_ADDR, FIFO_CONFIG, 0x10)) return -1;

    // ADC range 4096 nA (01), 100 samples/s (001), 411 us pulse = 18-bit (11) -> 0b0010_0111
    if (i2cWriteReg(MAX30102_ADDR, SPO2_CONFIG, 0x27)) return -1;

    // LED currents: 0x24 is about 7 mA. Raise if signal is small, lower if it maxes out
    if (i2cWriteReg(MAX30102_ADDR, LED1_PA, 0x24)) return -1;
    if (i2cWriteReg(MAX30102_ADDR, LED2_PA, 0x24)) return -1;

    // clear FIFO pointers so the FIFO starts empty
    if (i2cWriteReg(MAX30102_ADDR, FIFO_WR_PTR, 0x00)) return -1;
    if (i2cWriteReg(MAX30102_ADDR, OVF_COUNTER, 0x00)) return -1;
    if (i2cWriteReg(MAX30102_ADDR, FIFO_RD_PTR, 0x00)) return -1;

    // SpO2 mode (011): red and IR both on. Sampling starts here.
    if (i2cWriteReg(MAX30102_ADDR, MODE_CONFIG, 0x03)) return -1;

    return 0;
}

// The FIFO has 32 slots. Very rarely (about once every 140 samples, when the
// sensor's 100 Hz clock lines up with our 10 ms read) a read returns the OLD
// sample still sitting in a slot, from exactly 32 samples earlier. We keep a copy
// of the last 32 samples we returned, and if a new sample matches the one from
// 32 samples ago exactly (both red and IR, 18 bits each), it's that stale data:
// we repeat the previous good sample instead, so the timing stays the same.
static uint32_t histRed[32], histIr[32];   // last 32 samples returned
static uint8_t  histIdx = 0;               // slot that is 32 samples old
static uint32_t prevRed = 0, prevIr = 0;   // last good sample

// Reads the samples waiting in the FIFO (up to maxSamples) into red[] and ir[].
// Returns the number of samples read, or -1 if the sensor did not respond.
//
// FIFO_WR_PTR, OVF_COUNTER and FIFO_RD_PTR are registers 0x04-0x06, so they are
// read together in ONE 3-byte transfer, so all three come from the same moment.
// The newest sample is left in the FIFO and read on the next call (10 ms later).
int readPPG(uint32_t *red, uint32_t *ir, int maxSamples) {
    uint8_t ptrs[3];   // [0] FIFO_WR_PTR, [1] OVF_COUNTER, [2] FIFO_RD_PTR
    uint8_t data[6];

    if (i2cReadRegs(MAX30102_ADDR, FIFO_WR_PTR, ptrs, 3)) return -1;

    // pointers are 5 bits (0-31) and wrap around, so mask the difference
    int numSamples = (ptrs[0] - ptrs[2]) & 0x1F;

    // WR == RD means empty OR completely full. OVF_COUNTER > 0 means it is full.
    if (numSamples == 0 && ptrs[1] != 0) numSamples = 32;

    // leave the newest sample for next time
    if (numSamples > 0) numSamples--;

    if (numSamples > maxSamples) numSamples = maxSamples;

    for (int i = 0; i < numSamples; i++) {
        // one sample = 6 bytes: red (3 bytes) then IR (3 bytes), MSB first
        if (i2cReadRegs(MAX30102_ADDR, FIFO_DATA, data, 6)) return -1;

        // combine 3 bytes and keep the 18 data bits
        uint32_t r = (((uint32_t)data[0] << 16) | ((uint32_t)data[1] << 8) | data[2]) & 0x3FFFF;
        uint32_t x = (((uint32_t)data[3] << 16) | ((uint32_t)data[4] << 8) | data[5]) & 0x3FFFF;

        // stale sample from 32 slots ago? use the previous good sample instead
        if (r == histRed[histIdx] && x == histIr[histIdx]) {
            r = prevRed;
            x = prevIr;
        }

        red[i] = r;
        ir[i]  = x;
        prevRed = r;
        prevIr  = x;

        // remember it (overwrites the sample from 32 ago)
        histRed[histIdx] = r;
        histIr[histIdx]  = x;
        histIdx = (histIdx + 1) & 0x1F;
    }
    return numSamples;
}
