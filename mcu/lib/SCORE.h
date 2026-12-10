// SCORE.h
// Kathy Guo
// 12/5/2026
//
// Physiological response score (task 4C): 0-100, how far the person has moved
// from their own resting baseline.
//
// Calibration records the resting HR (mean and SD), RMSSD, and the spread of
// the filtered GSR. While questioning, four parts (each 0-1) are combined with
// weights: HR rise, HRV drop, GSR level, and recent SCRs. Only increases count.
// A part with no data (no finger, no FPGA frames) is left out and the other
// weights are rescaled. The result is smoothed over about 1 s.
//
// The constants are starting points to tune on recorded sessions (Phase 5).
// No hardware access, so it builds on a laptop.

#ifndef SCORE_H
#define SCORE_H

#include <stdint.h>

///////////////////////////////////////////////////////////////////////////////
// Constants
///////////////////////////////////////////////////////////////////////////////

// Weights (need not add to 1; they are rescaled over the parts available)
#define SCORE_W_HR          0.25f
#define SCORE_W_HRV         0.10f
#define SCORE_W_GSR         0.35f
#define SCORE_W_SCR         0.30f

// Heart rate
#define SCORE_HR_SD_MIN     3.0f     // bpm; floor so a steady baseline isn't too sensitive
#define SCORE_HR_Z_FULL     4.0f     // SDs above baseline for a full HR part (12 bpm at the floor)
#define SCORE_HRV_DROP_FULL 0.5f     // RMSSD 50 % below baseline = full HRV part

// GSR (ADC codes, 62.5 uV each). +1 if more sweat makes the filtered value go
// up (what gsr_features.sv assumes). If not, flip this and the slope test there.
#define SCORE_GSR_SIGN      1
#define SCORE_GSR_SD_FULL   5.0f     // resting SDs above baseline for a full GSR part
#define SCORE_GSR_MIN_RANGE 400.0f   // codes (25 mV); floor for the full-scale delta
#define SCORE_SCR_AMP_FULL  400.0f   // codes; an SCR this big adds a full SCR part
#define SCORE_SCR_DECAY     0.998f   // per 10 ms pass (5 s time constant)

// Minimum calibration data for a part to be used
#define SCORE_MIN_BEATS     5        // beats with a heart rate
#define SCORE_MIN_RMSSD     3        // beats with an RMSSD
#define SCORE_MIN_GSR       64       // GSR samples (2 s at 32 Hz)

// Inputs older than this are treated as missing (in 10 ms passes)
#define SCORE_HR_STALE      300      // 3 s without a beat
#define SCORE_GSR_STALE     100      // 1 s without a GSR sample

#define SCORE_SMOOTH        0.01f    // per 10 ms pass (1 s time constant)

///////////////////////////////////////////////////////////////////////////////
// Types
///////////////////////////////////////////////////////////////////////////////

typedef struct {
    int      live;            // 0 = calibrating, 1 = questioning

    // calibration sums
    uint32_t hrN;   float hrSum, hrSq;
    uint32_t rmN;   float rmSum;
    uint32_t gN;    float gMean, gM2;      // Welford running mean / variance

    // baselines (set by scoreEndCal)
    int      hrOk, rmOk, gsrOk;
    float    hrBase, hrSd;                 // bpm
    float    rmBase;                       // ms
    float    gsrSd, gsrRange;              // codes

    // latest inputs
    float    hr, rmssd;
    uint32_t hrAge;                        // passes since the last beat
    int16_t  delta;
    uint32_t gsrAge;                       // passes since the last GSR sample
    int      haveScr;
    uint8_t  lastScr;                      // FPGA scr_count last seen
    float    phasic;                       // decaying SCR sum

    // output
    float    cHr, cHrv, cGsr, cScr;        // parts, 0..1, or -1 if left out
    float    smooth;
    int      haveSmooth;
    uint32_t scrEvents;                    // SCRs since questioning began
} Score;

///////////////////////////////////////////////////////////////////////////////
// Function prototypes
///////////////////////////////////////////////////////////////////////////////

/* Clears everything and starts collecting calibration data. Call when
 * calibration starts and on Reset. */
void scoreReset(Score *s);

/* Each detected beat with a heart rate (hr_bpm > 0). rmssd_ms may be 0. */
void scoreBeat(Score *s, float hr_bpm, float rmssd_ms);

/* Finger lifted: the heart-rate parts drop out until the next beat. */
void scoreNoFinger(Score *s);

/* Each new GSR sample from the FPGA frame. */
void scoreGsr(Score *s, int16_t filtered, int16_t delta,
              uint8_t scr_count, uint16_t scr_amp);

/* End of calibration: works out the baselines and starts scoring. */
void scoreEndCal(Score *s);

/* Once per 10 ms pass.
 *    -- return: score 0..100, or -1 while calibrating / with no inputs */
int scoreTick(Score *s);

#endif
