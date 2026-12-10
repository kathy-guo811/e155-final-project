"""Generate test vectors for gsr_filter.sv.

Writes filter_in.hex, filter_expected.hex and filter_vectors.png to OUTPUT_DIR.
Usage:  python3 gen_filter_vectors.py OUTPUT_DIR
"""
import sys
from pathlib import Path

import numpy as np

FS = 32          # samples per second
LSB = 62.5e-6    # volts per code
K = 3            # must match gsr_filter's K
N = 1024         # samples (32 s)


def make_signal(seed=155):
    """Builds a fake noisy GSR signal and turns it into 16-bit ADC codes."""
    rng = np.random.default_rng(seed)
    t = np.arange(N) / FS
    v = 0.50 + 0.002 * t                              # baseline + drift
    for onset, amp in [(8.0, 0.12), (20.0, 0.06)]:    # two skin responses
        tt = np.clip(t - onset, 0, None)
        v += amp * (1 - np.exp(-tt / 0.5)) * np.exp(-tt / 4.0)
    v += rng.normal(0, 0.002, N)                      # noise
    v[[300, 650]] += 0.03                             # motion spikes
    codes = np.round(v / LSB).astype(int)
    return np.clip(codes, -32768, 32767)


def iir_filter(x, k=K):
    """Runs the samples through an exact copy of the FPGA filter (Python >> matches SV >>>)."""
    y = []
    acc = None
    for s in x:
        acc = (s << k) if acc is None else acc + s - (acc >> k)
        y.append(acc >> k)
    return np.array(y)

def write_hex(path, values):
    """Writes each value to a file as a 4-digit hex number, one per line."""
    with open(path, "w") as f:
        for v in values:
            f.write(f"{int(v) & 0xFFFF:04x}\n")
          
def main():
    """Makes the signal, filters it, saves the hex files, and plots both if matplotlib is installed."""
    out = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    out.mkdir(parents=True, exist_ok=True)

    x = make_signal()
    y = iir_filter(x)
    write_hex(out / "filter_in.hex", x)
    write_hex(out / "filter_expected.hex", y)
    print(f"wrote {N} vectors to {out}/")
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        t = np.arange(N) / FS
        plt.figure(figsize=(10, 4))
        plt.plot(t, x * LSB, lw=0.7, alpha=0.5, label="raw input")
        plt.plot(t, y * LSB, lw=1.6, label=f"IIR output (alpha = 1/{2**K})")
        plt.xlabel("time (s)")
        plt.ylabel("voltage (V)")
        plt.title("GSR filter test vectors")
        plt.legend()
        plt.tight_layout()
        plt.savefig(out / "filter_vectors.png", dpi=150)
        print(f"wrote {out}/filter_vectors.png")
    except ImportError:
        pass

if __name__ == "__main__":
    main()
