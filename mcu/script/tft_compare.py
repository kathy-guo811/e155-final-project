"""Live UART view to compare with the TFT (spec: "compare displayed values
with UART output").

Shows the same things the TFT shows, from the MCU's UART stream:
  top:    PPG waveform (IR, band-passed by ppg_model.py, same as the MCU)
  middle: GSR waveform (filtered value from the FPGA's G lines)
  bottom: the numbers on the TFT: HR, GSR delta, SCR events, score, phase

Usage (put this file in mcu/script/ next to ppg_model.py):
  python3 tft_compare.py PORT --log run.txt     live, also saves every line
  python3 tft_compare.py --replay run.txt       play back a saved log
  python3 tft_compare.py --replay run.txt --snapshot out.png
Needs: pip install pyserial numpy matplotlib
"""
import argparse
import threading
import time
from collections import deque
from pathlib import Path

import numpy as np

from ppg_model import FS, PPGProcessor

lock = threading.Lock()
GSR_FS = 32


class Stream:
    def __init__(self, keep_s):
        self.ppg = deque(maxlen=int(keep_s * FS))
        self.gsr = deque(maxlen=int(keep_s * GSR_FS))
        self.proc = PPGProcessor()
        self.hr = None          # bpm, latest B line
        self.delta = None       # latest G delta
        self.scr = None         # latest S scr_events
        self.score = None       # latest S score
        self.second = None      # latest S second
        self.phase = "idle"

    def feed(self, line):
        p = line.strip().split(",")
        try:
            with lock:
                if p[0] == "P" and len(p) == 3:
                    self.proc.process(int(p[2]))
                    self.ppg.append(self.proc.y)
                elif p[0] == "G" and len(p) == 9:
                    self.gsr.append(int(p[3]))
                    self.delta = int(p[5])
                elif p[0] == "B" and len(p) >= 4:
                    if int(p[2]):
                        self.hr = int(p[3]) / 10
                elif p[0] == "S" and len(p) >= 6:
                    self.second, self.score = int(p[1]), int(p[2])
                    self.scr = int(p[5])
                elif line.startswith("# CAL START"):
                    self.phase = "calibrating"
                elif line.startswith("# QUESTION START"):
                    self.phase = "questioning"
                elif line.startswith("# SESSION DONE"):
                    self.phase = "done: " + line.split("DONE", 1)[1].strip()
                elif line.startswith("# RESET"):
                    self.phase = "idle"
                elif line.startswith("# finger off"):
                    self.hr = None
        except ValueError:
            pass        # half-received line


def reader_serial(port, baud, s, log):
    import serial
    with serial.Serial(port, baud, timeout=1) as ser:
        ser.reset_input_buffer()
        while True:
            raw = ser.readline()
            if not raw:
                continue
            line = raw.decode("ascii", errors="replace")
            if log:
                log.write(line.rstrip("\r\n") + "\n")
                log.flush()
            s.feed(line)


def reader_replay(path, s, realtime):
    for line in Path(path).read_text(errors="replace").splitlines():
        s.feed(line)
        if realtime and line.startswith("P,"):
            time.sleep(1 / FS)


def fmt(v, f="{}"):
    return "--" if v is None else f.format(v)


def make_figure():
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(3, 1, figsize=(10, 7), height_ratios=[3, 3, 1.4])
    l_p, = ax[0].plot([], [], lw=1, color="#d6455a")
    ax[0].set_ylabel("PPG (band-passed IR)")
    l_g, = ax[1].plot([], [], lw=1.5, color="#2a78d6")
    ax[1].set_ylabel("GSR filtered (codes)")
    ax[1].set_xlabel("seconds (most recent at right)")
    ax[2].axis("off")
    txt = ax[2].text(0.0, 0.5, "", family="monospace", fontsize=14, va="center")
    for a in ax[:2]:
        a.spines[["top", "right"]].set_visible(False)
    fig.tight_layout()
    return fig, (ax, l_p, l_g, txt)


def update(s, h):
    ax, l_p, l_g, txt = h
    with lock:
        ppg, gsr = np.array(s.ppg), np.array(s.gsr)
        nums = (f"HR {fmt(s.hr, '{:.0f}')} bpm   GSR Δ {fmt(s.delta)}   "
                f"SCR {fmt(s.scr)}   score {fmt(s.score)}\n"
                f"second {fmt(s.second)}   {s.phase}")
    for line, y, fs, a in ((l_p, ppg, FS, ax[0]), (l_g, gsr, GSR_FS, ax[1])):
        if len(y) < 2:
            continue
        t = (np.arange(len(y)) - len(y)) / fs
        line.set_data(t, y)
        a.set_xlim(t[0], 0)
        lo, hi = float(y.min()), float(y.max())
        pad = max(1.0, 0.1 * (hi - lo))
        a.set_ylim(lo - pad, hi + pad)
    txt.set_text(nums)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", nargs="?")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--log", help="save every received line to this file")
    ap.add_argument("--replay", help="play back a saved log instead of a port")
    ap.add_argument("--snapshot", help="with --replay: save a PNG of the end and exit")
    ap.add_argument("--window", type=float, default=8, help="seconds shown (default 8)")
    a = ap.parse_args()
    if not a.port and not a.replay:
        ap.error("give a PORT or --replay LOG")

    s = Stream(a.window)
    if a.snapshot:
        import matplotlib
        matplotlib.use("Agg")
        reader_replay(a.replay, s, realtime=False)
        fig, h = make_figure()
        update(s, h)
        fig.savefig(a.snapshot, dpi=110)
        print(f"saved {a.snapshot}")
        return

    import matplotlib.pyplot as plt
    from matplotlib.animation import FuncAnimation
    log = open(a.log, "w") if a.log else None
    if a.replay:
        th = threading.Thread(target=reader_replay, args=(a.replay, s, True), daemon=True)
    else:
        th = threading.Thread(target=reader_serial, args=(a.port, a.baud, s, log), daemon=True)
    th.start()
    fig, h = make_figure()
    anim = FuncAnimation(fig, lambda _: update(s, h), interval=100,  # noqa: F841
                         cache_frame_data=False)
    try:
        plt.show()
    finally:
        if log:
            log.close()


if __name__ == "__main__":
    main()
