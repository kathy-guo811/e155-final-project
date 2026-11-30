// PPG_PROC.h
// Kathy Guo
// 11/29/2026
//
// PPG beat detection, heart rate and beat intervals (task 2B).
// Port of PPGProcessor in mcu/script/ppg_model.py. Change both together.
//
// Feed ppgProcess() one MAX30102 IR sample every 10 ms (100 Hz):
//   1. IR < PPG_FINGER_MIN: no finger -> reset and return
//   2. subtract the first sample, negate (raw DIPS at each beat)
//   3. band-pass 0.5-4 Hz (2nd-order Butterworth, two biquads)
//   4. envelope follows the peaks and decays; threshold = env / 2
//   5. above threshold -> track the max; back below -> the max is a beat
//   6. refractory = max(300 ms, half the average IBI), skips the dicrotic notch
//   7. IBI kept if 300-2000 ms and within 0.7-1.3x the median of recent IBIs
//      (a missed faint beat makes an IBI twice as long; rejected IBIs are
//      reported as 0 and not stored; 3 rejections in a row clear the history
//      in case HR really changed). HR = 60000 / median of the last 5 IBIs.
//
// No hardware access, so the same file also builds on a laptop
// (mcu/test/test_ppg_proc.c).

#ifndef PPG_PROC_H
#define PPG_PROC_H

#include <stdint.h>

///////////////////////////////////////////////////////////////////////////////
// Constants (must match ppg_model.py)
///////////////////////////////////////////////////////////////////////////////

#define PPG_FS            100      // samples per second
#define PPG_DT_MS         10       // ms per sample
#define PPG_FINGER_MIN    50000    // IR counts; below this nothing is on the sensor
#define PPG_WARMUP        200      // samples (2 s) for the filter to settle
#define PPG_ENV_DECAY     0.995f   // per sample (time constant 2 s)
#define PPG_THR_FRAC      0.35f    // real beats vary a lot in height
#define PPG_MIN_THR       30.0f    // filtered counts
#define PPG_REFRACT_MIN   30       // samples (300 ms)
#define PPG_IBI_MIN_MS    300      // 200 bpm
#define PPG_IBI_MAX_MS    2000     // 30 bpm
#define PPG_HR_AVG        5        // HR = median of this many IBIs
#define PPG_IBI_HIST      8        // IBIs kept for RMSSD
#define PPG_IBI_LO        0.7f     // accept an IBI only within LO..HI x the recent median
#define PPG_IBI_HI        1.3f
#define PPG_IBI_CHECK_MIN 3        // stored IBIs needed before checking
#define PPG_MAX_REJECTS   3        // rejections in a row -> clear the history

///////////////////////////////////////////////////////////////////////////////
// Types
///////////////////////////////////////////////////////////////////////////////

typedef struct {
    uint32_t idx;      // sample index of the peak (since the last reset)
    uint16_t ibi_ms;   // time since the previous beat, 0 if not a valid IBI
    float    hr_bpm;   // median HR of the last PPG_HR_AVG IBIs (0 until the first IBI)
} PpgBeat;

typedef struct {
    uint32_t n;                     // samples since reset
    int      have_offset;
    float    offset;
    float    z[2][2];               // biquad states
    float    y;                     // latest filtered sample (for plotting)
    float    env;
    int      in_peak;
    float    pk_val;
    uint32_t pk_idx;
    int      have_last;
    uint32_t last_beat;
    uint16_t ibis[PPG_IBI_HIST];    // ring buffer of valid IBIs
    uint8_t  ibi_head;              // next slot to write
    uint8_t  ibi_count;             // valid entries (up to PPG_IBI_HIST)
    float    hr;
    uint8_t  rejects;               // IBIs rejected in a row
    int      finger;                // 1 while a finger is on the sensor
} PpgProc;

///////////////////////////////////////////////////////////////////////////////
// Function prototypes
///////////////////////////////////////////////////////////////////////////////

/* Clears all state. Call once at start (ppgProcess also calls it when the
 * finger is lifted). */
void ppgReset(PpgProc *p);

/* Processes one IR sample.
 *    -- raw: 18-bit IR count from the MAX30102
 *    -- beat: filled in when a beat is found
 *    -- return: 1 if a beat was found, 0 otherwise */
int ppgProcess(PpgProc *p, uint32_t raw, PpgBeat *beat);

/* RMSSD (ms) of the last PPG_IBI_HIST IBIs: the pulse-rate variability. */
float ppgRmssd(const PpgProc *p);

#endif
