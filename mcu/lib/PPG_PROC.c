// PPG_PROC.c
// Kathy Guo
// 11/29/2026
//
// PPG beat detection (task 2B). See PPG_PROC.h for the steps.
// Floats are fine here: the STM32L432 has a hardware FPU, and this runs
// 100 times a second.

#include <math.h>
#include "PPG_PROC.h"

// Band-pass 0.5-4 Hz at 100 Hz: scipy.signal.butter(2, [0.5, 4], btype='band',
// fs=100, output='sos'). Per section: b0 b1 b2 a1 a2 (a0 = 1).
static const float SOS[2][5] = {
    {0.01043241f, 0.02086483f, 0.01043241f, -1.71784459f, 0.76348856f},
    {1.0f,        -2.0f,       1.0f,        -1.95853094f, 0.95970793f},
};

void ppgReset(PpgProc *p) {
    // zero every field (no memset so this has no library dependency)
    uint8_t *b = (uint8_t *) p;
    for (unsigned i = 0; i < sizeof(*p); i++) b[i] = 0;
}

// Two biquads in direct form II transposed
static float bandpass(PpgProc *p, float x) {
    for (int s = 0; s < 2; s++) {
        const float *c = SOS[s];
        float y   = c[0] * x + p->z[s][0];
        p->z[s][0] = c[1] * x - c[3] * y + p->z[s][1];
        p->z[s][1] = c[2] * x - c[4] * y;
        x = y;
    }
    return x;
}

// Median of the newest k IBIs in the ring buffer (1 <= k <= PPG_IBI_HIST).
// Copies them out, sorts the copy (insertion sort, k is at most 8), and takes
// the middle one, or the mean of the two middle ones when k is even.
static float medianRecentIbi(const PpgProc *p, int k) {
    uint16_t v[PPG_IBI_HIST];
    for (int i = 0; i < k; i++) {
        v[i] = p->ibis[(p->ibi_head + PPG_IBI_HIST - 1 - i) % PPG_IBI_HIST];
    }
    for (int i = 1; i < k; i++) {
        uint16_t x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
        v[j + 1] = x;
    }
    if (k % 2) return v[k / 2];
    return (v[k / 2 - 1] + v[k / 2]) / 2.0f;
}

// Newest PPG_HR_AVG IBIs, or all of them if fewer are stored
static int recentCount(const PpgProc *p) {
    return p->ibi_count < PPG_HR_AVG ? p->ibi_count : PPG_HR_AVG;
}

static uint32_t refractory(const PpgProc *p) {
    if (p->ibi_count >= PPG_IBI_CHECK_MIN) {
        uint32_t half = (uint32_t) (medianRecentIbi(p, recentCount(p)) / 2) / PPG_DT_MS;
        return half > PPG_REFRACT_MIN ? half : PPG_REFRACT_MIN;
    }
    return PPG_REFRACT_MIN;
}

int ppgProcess(PpgProc *p, uint32_t raw, PpgBeat *beat) {
    // 1. no finger: start over (filter, offset and beat history)
    if (raw < PPG_FINGER_MIN) {
        if (p->finger || p->n) ppgReset(p);
        return 0;
    }
    p->finger = 1;

    // 2. remove the DC level and flip so beats point up
    if (!p->have_offset) {
        p->offset = (float) raw;
        p->have_offset = 1;
    }
    uint32_t idx = p->n++;

    // 3. band-pass
    float y = bandpass(p, -((float) raw - p->offset));
    p->y = y;

    // 4. envelope and threshold
    p->env *= PPG_ENV_DECAY;
    if (y > p->env) p->env = y;
    float thr = PPG_THR_FRAC * p->env;
    if (thr < PPG_MIN_THR) thr = PPG_MIN_THR;

    if (idx < PPG_WARMUP) return 0;

    // 5. peak search
    if (!p->in_peak) {
        int ok = !p->have_last || (idx - p->last_beat) >= refractory(p);
        if (y > thr && ok) {
            p->in_peak = 1;
            p->pk_val  = y;
            p->pk_idx  = idx;
        }
        return 0;
    }

    if (y > p->pk_val) {
        p->pk_val = y;
        p->pk_idx = idx;
    }
    if (y >= thr) return 0;

    // y fell back below the threshold: the peak is over, pk_idx is the beat
    p->in_peak = 0;
    uint32_t ibi = 0;
    if (p->have_last) {
        ibi = (p->pk_idx - p->last_beat) * PPG_DT_MS;
        int ok = ibi >= PPG_IBI_MIN_MS && ibi <= PPG_IBI_MAX_MS;
        if (ok && p->ibi_count >= PPG_IBI_CHECK_MIN) {
            // does it fit the recent rhythm? (a missed beat doubles the IBI)
            float med = medianRecentIbi(p, recentCount(p));
            ok = ibi >= PPG_IBI_LO * med && ibi <= PPG_IBI_HI * med;
        }
        if (ok) {
            p->rejects = 0;
            p->ibis[p->ibi_head] = (uint16_t) ibi;
            p->ibi_head = (p->ibi_head + 1) % PPG_IBI_HIST;
            if (p->ibi_count < PPG_IBI_HIST) p->ibi_count++;
            p->hr = 60000.0f / medianRecentIbi(p, recentCount(p));
        } else {
            ibi = 0;   // missed/extra beat or a gap: not a real IBI
            if (++p->rejects >= PPG_MAX_REJECTS) {
                // that many misfits in a row: HR really changed, start over
                p->ibi_count = 0;
                p->ibi_head  = 0;
                p->rejects   = 0;
            }
        }
    }
    p->have_last = 1;
    p->last_beat = p->pk_idx;

    beat->idx    = p->pk_idx;
    beat->ibi_ms = (uint16_t) ibi;
    beat->hr_bpm = p->hr;
    return 1;
}

float ppgRmssd(const PpgProc *p) {
    if (p->ibi_count < 2) return 0.0f;
    float sum = 0.0f;
    // oldest to newest, squared successive differences
    int start = (p->ibi_head + PPG_IBI_HIST - p->ibi_count) % PPG_IBI_HIST;
    for (int i = 1; i < p->ibi_count; i++) {
        float d = (float) p->ibis[(start + i) % PPG_IBI_HIST]
                - (float) p->ibis[(start + i - 1) % PPG_IBI_HIST];
        sum += d * d;
    }
    return sqrtf(sum / (p->ibi_count - 1));
}