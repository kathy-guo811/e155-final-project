"""PPG beat detection: Python model of mcu/lib/PPG_PROC.c (task 2B).

The C code is a line-by-line port of PPGProcessor below, so if you change a
constant or a step here, change it there too (and the other way around).

Pipeline, once per 100 Hz sample of the MAX30102 IR channel:
  1. Finger check: IR below FINGER_MIN means nothing is on the sensor -> reset.
  2. Subtract the first sample (so the filter does not start with a 150k step)
     and negate. The raw signal DIPS at each heartbeat (more blood absorbs more
     light), so negating makes the beats point up.
  3. Band-pass 0.5-4 Hz: 2nd-order Butterworth, as two biquads. Removes the DC
     level, breathing/drift (< 0.5 Hz) and noise (> 4 Hz = 240 bpm).
  4. Envelope: env follows the peaks and decays between them. thr = env / 2.
  5. Peak search: when y rises above thr (and we are past the refractory
     period), track the max until y falls below thr again. The max is the beat.
  6. Refractory period = max(300 ms, half the average beat interval), so the
     dicrotic notch (the second bump in each beat) is not counted as a beat.
  7. Beat interval (IBI) = time between peaks, kept if 300-2000 ms
     (30-200 bpm) AND within 0.7-1.3x the median of the recent IBIs. A real
     pulse often has a few very faint beats; missing one makes an IBI twice
     as long, which would drag HR down and blow up RMSSD. Rejected IBIs are
     reported as 0 and not stored. After 3 rejections in a row the history is
     cleared, in case the heart rate really did change that much.
     HR = 60000 / median of the last 5 IBIs. RMSSD over the last 8 IBIs is
     the pulse-rate-variability number.

Usage:
  python3 ppg_model.py synth OUT_DIR       make synthetic PPG with known beats,
                                           run the detector, score it, write the
                                           C table + truth file + plot
  python3 ppg_model.py run LOG [--plot]    run the detector on a UART log
                                           (P,red,ir lines) or a CSV of IR values
  python3 ppg_model.py check LOG TRUTH     score the MCU's B,... lines against
                                           a truth file from `synth`
"""
import argparse
import sys
from pathlib import Path

import numpy as np

FS = 100                 # samples per second
DT_MS = 1000 // FS       # 10 ms per sample

# Band-pass 0.5-4 Hz, from scipy.signal.butter(2, [0.5, 4], btype='band',
# fs=100, output='sos'). Each row: b0 b1 b2 a0 a1 a2 (a0 = 1).
SOS = np.array([
    [0.01043241, 0.02086483, 0.01043241, 1.0, -1.71784459, 0.76348856],
    [1.0,        -2.0,       1.0,        1.0, -1.95853094, 0.95970793],
])

FINGER_MIN = 50000       # IR counts; below this no finger is on the sensor
WARMUP = 2 * FS          # samples to let the filter settle before detecting
ENV_DECAY = 0.995        # envelope decay per sample (time constant 2 s)
THR_FRAC = 0.35          # threshold = THR_FRAC * envelope (real beats vary a lot in height)
MIN_THR = 30.0           # filtered counts; ignore anything smaller (noise)
REFRACT_MIN = 30         # samples (300 ms)
IBI_MIN_MS = 300         # 200 bpm
IBI_MAX_MS = 2000        # 30 bpm
HR_AVG = 5               # HR = median of this many IBIs
IBI_HIST = 8             # IBIs kept for RMSSD
IBI_LO, IBI_HI = 0.7, 1.3  # accept an IBI only within these x the recent median
IBI_CHECK_MIN = 3        # need this many stored IBIs before checking
MAX_REJECTS = 3          # this many rejections in a row -> clear the history


class PPGProcessor:
    """Same state and steps as PpgProc in PPG_PROC.c."""

    def __init__(self):
        self.reset()

    def reset(self):
        self.n = 0                     # samples since (re)start
        self.offset = None
        self.z = np.zeros((2, 2))      # biquad states (direct form II transposed)
        self.y = 0.0
        self.env = 0.0
        self.in_peak = False
        self.pk_val = 0.0
        self.pk_idx = 0
        self.last_beat = None          # sample index of the last peak
        self.ibis = []                 # recent valid IBIs (ms), newest last
        self.hr = 0.0
        self.rejects = 0               # IBIs rejected in a row
        self.finger = False

    def _filter(self, x):
        for s in range(2):
            b0, b1, b2, _, a1, a2 = SOS[s]
            y = b0 * x + self.z[s, 0]
            self.z[s, 0] = b1 * x - a1 * y + self.z[s, 1]
            self.z[s, 1] = b2 * x - a2 * y
            x = y
        return x

    @staticmethod
    def _median(v):
        """Median the same way the C code does it (sort, middle or mean of the two)."""
        v = sorted(v)
        k = len(v)
        return v[k // 2] if k % 2 else (v[k // 2 - 1] + v[k // 2]) / 2

    def refractory(self):
        if len(self.ibis) >= IBI_CHECK_MIN:
            half = int(self._median(self.ibis[-HR_AVG:]) / 2) // DT_MS
            return max(REFRACT_MIN, half)
        return REFRACT_MIN

    def rmssd(self):
        if len(self.ibis) < 2:
            return 0.0
        d = np.diff(self.ibis[-IBI_HIST:])
        return float(np.sqrt(np.mean(d.astype(float) ** 2)))

    def process(self, raw):
        """Feed one IR sample. Returns None, or (peak_index, ibi_ms, hr_bpm)
        when a beat is found. ibi_ms is 0 for the first beat after a reset."""
        if raw < FINGER_MIN:
            if self.finger or self.n:
                self.reset()
            return None
        self.finger = True

        if self.offset is None:
            self.offset = raw
        idx = self.n
        self.n += 1

        y = self._filter(-(float(raw) - self.offset))
        self.y = y

        self.env *= ENV_DECAY
        if y > self.env:
            self.env = y
        thr = max(THR_FRAC * self.env, MIN_THR)

        if idx < WARMUP:
            return None

        if not self.in_peak:
            ok = self.last_beat is None or idx - self.last_beat >= self.refractory()
            if y > thr and ok:
                self.in_peak, self.pk_val, self.pk_idx = True, y, idx
            return None

        if y > self.pk_val:
            self.pk_val, self.pk_idx = y, idx
        if y >= thr:
            return None

        # y fell back below the threshold: the peak is over
        self.in_peak = False
        ibi = 0
        if self.last_beat is not None:
            ibi = (self.pk_idx - self.last_beat) * DT_MS
            ok = IBI_MIN_MS <= ibi <= IBI_MAX_MS
            if ok and len(self.ibis) >= IBI_CHECK_MIN:
                med = self._median(self.ibis[-HR_AVG:])
                ok = IBI_LO * med <= ibi <= IBI_HI * med
            if ok:
                self.rejects = 0
                self.ibis = (self.ibis + [ibi])[-IBI_HIST:]
                self.hr = 60000.0 / self._median(self.ibis[-HR_AVG:])
            else:
                ibi = 0          # missed/extra beat or a gap: not a real IBI
                self.rejects += 1
                if self.rejects >= MAX_REJECTS:
                    self.ibis, self.rejects = [], 0   # HR really changed: start over
        self.last_beat = self.pk_idx
        return self.pk_idx, ibi, self.hr


def detect(raw):
    """Run the processor over a whole array. Returns (beats, filtered)."""
    p = PPGProcessor()
    beats, filt = [], np.zeros(len(raw))
    for i, x in enumerate(raw):
        b = p.process(int(x))
        filt[i] = p.y
        if b:
            beats.append(b)
    return beats, filt


# --------------------------------------------------------------------------
# Synthetic PPG with known beat times
# --------------------------------------------------------------------------

def make_intervals(seed=155):
    """Beat intervals (ms): four 15 s segments at 60, 75, 100 and 140 bpm, with
    a slow +/-40 ms breathing variation (like real sinus arrhythmia)."""
    rng = np.random.default_rng(seed)
    ibis, t = [], 0.0
    for bpm in (60, 75, 100, 140):
        seg_end = t + 15000
        base = 60000 / bpm
        while t < seg_end:
            ibi = base + 40 * (base / 1000) * np.sin(2 * np.pi * 0.25 * t / 1000)
            ibi += rng.normal(0, 5)
            ibis.append(int(round(ibi / DT_MS)) * DT_MS)   # whole samples
            t += ibis[-1]
    return np.array(ibis)


def make_synthetic(ibis, seed=155, dc=150000, ac=800, noise=10, artifact=False):
    """Raw MAX30102-style IR counts. Returns (raw, systolic_peak_indices).

    Each beat is a systolic Gaussian plus a smaller dicrotic one, with timing
    that shrinks a bit at high HR. The pulse is subtracted from the DC level
    (raw dips at each beat), plus breathing wander, slow drift and noise."""
    rng = np.random.default_rng(seed + 1)
    onsets = np.concatenate([[1000], 1000 + np.cumsum(ibis)])   # ms
    n = int((onsets[-1] + 1000) / DT_MS)
    t = np.arange(n) * DT_MS
    pulse = np.zeros(n)
    peaks = []
    for k, t0 in enumerate(onsets[:-1]):
        s = np.sqrt(ibis[k] / 1000)                  # shape scale
        tsys, tdia = t0 + 150 * s, t0 + 380 * s
        pulse += np.exp(-0.5 * ((t - tsys) / (55 * s)) ** 2)
        pulse += 0.35 * np.exp(-0.5 * ((t - tdia) / (80 * s)) ** 2)
        peaks.append(int(round(tsys / DT_MS)))
    wander = 300 * np.sin(2 * np.pi * 0.25 * t / 1000) + 2000 * t / t[-1]
    raw = dc - ac * pulse + wander + rng.normal(0, noise, n)
    if artifact:
        raw[int(n * 0.4):int(n * 0.4) + 30] += 3000
    return np.clip(np.round(raw), 0, 2**18 - 1).astype(int), np.array(peaks)


def score(true_idx, det_idx, det_ibi, tol=8):
    """Match detected peaks to true peaks after removing the constant filter
    delay. tol is in samples (80 ms). Returns a dict of results."""
    true_idx, det_idx = np.asarray(true_idx), np.asarray(det_idx)
    # constant delay = median distance from each detection to its nearest true peak
    near = true_idx[np.abs(det_idx[:, None] - true_idx[None, :]).argmin(1)]
    delay = int(np.median(det_idx - near))
    shifted = det_idx - delay
    matched = {}                                   # true index -> detection number
    for j, d in enumerate(shifted):
        i = np.abs(true_idx - d).argmin()
        if abs(true_idx[i] - d) <= tol and i not in matched:
            matched[i] = j
    tp = len(matched)
    # IBI error on pairs of consecutive matched beats
    errs = []
    for i, j in matched.items():
        if i - 1 in matched and matched[i - 1] == j - 1 and det_ibi[j] > 0:
            errs.append(det_ibi[j] - (true_idx[i] - true_idx[i - 1]) * DT_MS)
    errs = np.abs(errs) if errs else np.array([0])
    return dict(true=len(true_idx), detected=len(det_idx), tp=tp,
                missed=len(true_idx) - tp, extra=len(det_idx) - tp,
                delay_ms=delay * DT_MS,
                ibi_err_mean=float(errs.mean()), ibi_err_max=float(errs.max()))


def print_score(r, skip_s):
    print(f"  true beats {r['true']} (after the first {skip_s} s), detected {r['detected']}, "
          f"matched {r['tp']}, missed {r['missed']}, extra {r['extra']}")
    print(f"  filter delay {r['delay_ms']} ms; IBI error mean {r['ibi_err_mean']:.1f} ms, "
          f"max {r['ibi_err_max']:.0f} ms")
    ok = r['missed'] == 0 and r['extra'] == 0 and r['ibi_err_max'] <= 20
    print("  PASS" if ok else "  FAIL")
    return ok


def write_c_table(raw, path):
    lines = [
        "// PPG_SYNTH.h - generated by mcu/script/ppg_model.py synth. Do not edit.",
        "// Synthetic MAX30102 IR samples at 100 Hz with known beat intervals",
        "// (60, 75, 100, 140 bpm, 15 s each). Truth: ppg_synth_truth.csv",
        "#ifndef PPG_SYNTH_H", "#define PPG_SYNTH_H", "#include <stdint.h>",
        f"#define PPG_SYNTH_LEN {len(raw)}",
        "static const uint32_t ppgSynth[PPG_SYNTH_LEN] = {",
    ]
    for i in range(0, len(raw), 10):
        lines.append("    " + ", ".join(str(v) for v in raw[i:i + 10]) + ",")
    lines += ["};", "#endif", ""]
    Path(path).write_text("\n".join(lines))


def read_ir_log(path):
    """IR values from a UART log (P,red,ir lines) or a one-column CSV."""
    ir = []
    for line in Path(path).read_text().splitlines():
        parts = line.strip().split(",")
        if parts[0] == "P" and len(parts) >= 3:
            ir.append(int(parts[2]))
        elif len(parts) == 1 and parts[0].isdigit():
            ir.append(int(parts[0]))
    return np.array(ir)


def read_beat_log(path):
    """B,idx,ibi_ms,hr_x10,rmssd_x10,age lines printed by the MCU."""
    idx, ibi = [], []
    for line in Path(path).read_text().splitlines():
        parts = line.strip().split(",")
        if parts[0] == "B" and len(parts) >= 4:
            idx.append(int(parts[1]))
            ibi.append(int(parts[2]))
    return np.array(idx), np.array(ibi)


def plot(raw, filt, beats, title, path=None, true_idx=None):
    import matplotlib
    if path:
        matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    t = np.arange(len(raw)) / FS
    fig, ax = plt.subplots(3, 1, figsize=(11, 7), sharex=True)
    ax[0].plot(t, raw, lw=0.7)
    ax[0].set_ylabel("raw IR (counts)")
    ax[1].plot(t, filt, lw=0.7)
    bi = np.array([b[0] for b in beats], dtype=int)
    if len(bi):
        ax[1].plot(bi / FS, filt[bi], "rv", ms=4, label="detected")
    if true_idx is not None:
        ax[1].plot(true_idx / FS, np.zeros(len(true_idx)), "k|", ms=8, label="true systolic peak")
    ax[1].legend(loc="upper right")
    ax[1].set_ylabel("band-passed")
    hr = [(b[0] / FS, b[2]) for b in beats if b[1] > 0]
    if hr:
        ax[2].plot(*zip(*hr), ".-")
    ax[2].set_ylabel("HR (bpm)")
    ax[2].set_xlabel("time (s)")
    fig.suptitle(title)
    fig.tight_layout()
    if path:
        fig.savefig(path, dpi=110)
    else:
        plt.show()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("synth"); s.add_argument("out_dir")
    s.add_argument("--artifact", action="store_true", help="add a motion artifact")
    r = sub.add_parser("run"); r.add_argument("log"); r.add_argument("--plot", action="store_true")
    c = sub.add_parser("check"); c.add_argument("log"); c.add_argument("truth")
    a = ap.parse_args()

    if a.cmd == "synth":
        out = Path(a.out_dir); out.mkdir(parents=True, exist_ok=True)
        ibis = make_intervals()
        raw, peaks = make_synthetic(ibis, artifact=a.artifact)
        beats, filt = detect(raw)
        np.savetxt(out / "ppg_synth_ir.csv", raw, fmt="%d")
        np.savetxt(out / "ppg_synth_truth.csv", peaks, fmt="%d",
                   header="sample index of each true systolic peak (100 Hz)")
        write_c_table(raw, out / "PPG_SYNTH.h")
        skip = (WARMUP + FS) // FS     # detector is blind for the warm-up
        keep = peaks[peaks >= WARMUP + FS]
        beats_k = [b for b in beats if b[0] >= WARMUP + FS]   # same window as truth
        det = np.array([b[0] for b in beats_k]); ibi = np.array([b[1] for b in beats_k])
        print(f"Synthetic: {len(raw)} samples ({len(raw) / FS:.0f} s), {len(peaks)} beats")
        ok = print_score(score(keep, det, ibi), skip)
        for lo, hi, bpm in [(0, 15, 60), (15, 30, 75), (30, 45, 100), (45, 60, 140)]:
            seg = [b[2] for b in beats if b[1] and lo + 4 <= b[0] / FS - 1 < hi]
            print(f"  {bpm:3d} bpm segment: mean detected HR {np.mean(seg):6.1f} bpm")
        plot(raw, filt, beats, "Synthetic PPG", out / "ppg_synth.png", true_idx=peaks)
        sys.exit(0 if ok else 1)

    if a.cmd == "run":
        raw = read_ir_log(a.log)
        beats, filt = detect(raw)
        print(f"{len(raw)} samples ({len(raw) / FS:.1f} s), {len(beats)} beats")
        hrs = [b[2] for b in beats if b[1]]
        if hrs:
            print(f"HR: mean {np.mean(hrs):.1f} bpm, last {hrs[-1]:.1f} bpm")
        if a.plot:
            plot(raw, filt, beats, Path(a.log).name)

    if a.cmd == "check":
        idx, ibi = read_beat_log(a.log)
        truth = np.loadtxt(a.truth, dtype=int)
        # The MCU loops the 60 s table; only score the first pass
        keep = (idx >= WARMUP + FS) & (idx < truth[-1] + 50)
        idx, ibi = idx[keep], ibi[keep]
        truth = truth[truth >= WARMUP + FS]
        print(f"MCU log: {len(idx)} beats")
        sys.exit(0 if print_score(score(truth, idx, ibi), (WARMUP + FS) // FS) else 1)


if __name__ == "__main__":
    main()
