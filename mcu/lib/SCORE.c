// SCORE.c
// Kathy Guo
// 12/5/2026
//
// Physiological response score (task 4C). See SCORE.h.

#include <math.h>
#include "SCORE.h"

static float clamp01(float x) {
    if (x < 0.0f) return 0.0f;
    if (x > 1.0f) return 1.0f;
    return x;
}

void scoreReset(Score *s) {
    // zero every field (no memset, same as ppgReset)
    uint8_t *b = (uint8_t *) s;
    for (unsigned i = 0; i < sizeof(*s); i++) b[i] = 0;
    s->hrAge  = SCORE_HR_STALE;      // nothing seen yet
    s->gsrAge = SCORE_GSR_STALE;
    s->cHr = s->cHrv = s->cGsr = s->cScr = -1.0f;
}

void scoreBeat(Score *s, float hr_bpm, float rmssd_ms) {
    if (hr_bpm <= 0.0f) return;
    s->hr    = hr_bpm;
    s->rmssd = rmssd_ms;
    s->hrAge = 0;
    if (!s->live) {
        s->hrN++;
        s->hrSum += hr_bpm;
        s->hrSq  += hr_bpm * hr_bpm;
        if (rmssd_ms > 0.0f) {
            s->rmN++;
            s->rmSum += rmssd_ms;
        }
    }
}

void scoreNoFinger(Score *s) {
    s->hrAge = SCORE_HR_STALE;
}

void scoreGsr(Score *s, int16_t filtered, int16_t delta,
              uint8_t scr_count, uint16_t scr_amp) {
    s->delta  = delta;
    s->gsrAge = 0;

    if (!s->live) {
        // Welford: running mean and sum of squared differences
        float x = (float) filtered;
        s->gN++;
        float d = x - s->gMean;
        s->gMean += d / (float) s->gN;
        s->gM2   += d * (x - s->gMean);
    } else if (s->haveScr && scr_count != s->lastScr) {
        // new SCR(s) since the last frame; uint8_t math handles the wrap
        uint8_t n = (uint8_t) (scr_count - s->lastScr);
        s->phasic    += n * clamp01((float) scr_amp / SCORE_SCR_AMP_FULL);
        s->scrEvents += n;
    }
    s->lastScr = scr_count;
    s->haveScr = 1;
}

void scoreEndCal(Score *s) {
    s->hrOk = s->hrN >= SCORE_MIN_BEATS;
    if (s->hrOk) {
        s->hrBase = s->hrSum / s->hrN;
        float var = s->hrSq / s->hrN - s->hrBase * s->hrBase;
        s->hrSd = sqrtf(var > 0.0f ? var : 0.0f);
    }

    s->rmOk = s->rmN >= SCORE_MIN_RMSSD;
    if (s->rmOk) {
        s->rmBase = s->rmSum / s->rmN;
        if (s->rmBase < 1.0f) s->rmOk = 0;       // can't measure a drop from ~0
    }

    s->gsrOk = s->gN >= SCORE_MIN_GSR;
    if (s->gsrOk) {
        s->gsrSd    = sqrtf(s->gM2 / (float) s->gN);
        s->gsrRange = SCORE_GSR_SD_FULL * s->gsrSd;
        if (s->gsrRange < SCORE_GSR_MIN_RANGE) s->gsrRange = SCORE_GSR_MIN_RANGE;
    }

    s->live       = 1;
    s->phasic     = 0.0f;
    s->scrEvents  = 0;
    s->haveSmooth = 0;
}

int scoreTick(Score *s) {
    if (s->hrAge  < SCORE_HR_STALE)  s->hrAge++;
    if (s->gsrAge < SCORE_GSR_STALE) s->gsrAge++;
    if (!s->live) return -1;

    s->phasic *= SCORE_SCR_DECAY;

    float sum = 0.0f, wsum = 0.0f;
    int   hrFresh  = s->hrAge  < SCORE_HR_STALE;
    int   gsrFresh = s->gsrAge < SCORE_GSR_STALE;

    s->cHr = s->cHrv = s->cGsr = s->cScr = -1.0f;

    if (s->hrOk && hrFresh) {
        float sd = s->hrSd > SCORE_HR_SD_MIN ? s->hrSd : SCORE_HR_SD_MIN;
        s->cHr = clamp01((s->hr - s->hrBase) / sd / SCORE_HR_Z_FULL);
        sum  += SCORE_W_HR * s->cHr;
        wsum += SCORE_W_HR;
    }
    if (s->rmOk && hrFresh && s->rmssd > 0.0f) {
        s->cHrv = clamp01((s->rmBase - s->rmssd) / s->rmBase / SCORE_HRV_DROP_FULL);
        sum  += SCORE_W_HRV * s->cHrv;
        wsum += SCORE_W_HRV;
    }
    if (s->gsrOk && gsrFresh) {
        s->cGsr = clamp01(SCORE_GSR_SIGN * (float) s->delta / s->gsrRange);
        s->cScr = clamp01(s->phasic);
        sum  += SCORE_W_GSR * s->cGsr + SCORE_W_SCR * s->cScr;
        wsum += SCORE_W_GSR + SCORE_W_SCR;
    }

    if (wsum <= 0.0f) {          // no usable input at all
        s->haveSmooth = 0;
        return -1;
    }

    float raw = 100.0f * sum / wsum;
    if (!s->haveSmooth) {
        s->smooth     = raw;
        s->haveSmooth = 1;
    } else {
        s->smooth += (raw - s->smooth) * SCORE_SMOOTH;
    }
    return (int) (s->smooth + 0.5f);
}
