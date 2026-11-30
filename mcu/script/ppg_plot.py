"""Live plot of the MCU's UART stream (tasks 2A and 2B).

Reads the lines main.c prints over USART2 (ST-LINK virtual COM port):
  P,red,ir                                 one raw MAX30102 sample (100 Hz)
  B,idx,ibi_ms,hr_x10,rmssd_x10,age        a beat found by PPG_PROC.c
  # ...                                    status messages (printed here too)
Other lines (G,... GSR frames) are saved to the log but not plotted.

Panels: raw IR and red, the band-passed IR (computed here by ppg_model.py,
the same algorithm as the C code) with the MCU's beats marked, and the
MCU's HR. The title shows the measured sample rate, which should be
100 Hz: that is the 2A check that the timer read is keeping up.

Usage:
  python3 ppg_plot.py PORT                  live, e.g. /dev/tty.usbmodem1103 or COM5
  python3 ppg_plot.py PORT --log run1.txt   also save every line to a file
  python3 ppg_plot.py --replay run1.txt     play back a saved log
  python3 ppg_plot.py --replay run1.txt --snapshot run1.png
                                            save a picture of the whole log

  python3 -m serial.tools.list_ports        lists the ports if unsure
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


class Stream:
    """Everything parsed so far. Sample numbers count P lines since start."""

    def __init__(self, keep):
        self.n = 0
        self.t = deque(maxlen=keep)          # sample number
        self.red = deque(maxlen=keep)
        self.ir = deque(maxlen=keep)
        self.filt = deque(maxlen=keep)
        self.beats = deque(maxlen=200)       # (sample number, hr, ibi, rmssd)
        self.hr_t, self.hr = deque(maxlen=400), deque(maxlen=400)
        self.arrivals = deque(maxlen=500)    # host time of each P line
        self.proc = PPGProcessor()           # for the filtered trace only

    def feed(self, line):
        parts = line.strip().split(",")
        if not parts or not parts[0]:
            return
        with lock:
            if parts[0] == "P" and len(parts) >= 3:
                try:
                    red, ir = int(parts[1]), int(parts[2])
                except ValueError:
                    return
                self.proc.process(ir)
                self.t.append(self.n); self.red.append(red); self.ir.append(ir)
                self.filt.append(self.proc.y)
                self.arrivals.append(time.monotonic())
                self.n += 1
            elif parts[0] == "B" and len(parts) >= 6:
                ibi, hr, rmssd, age = int(parts[2]), int(parts[3]) / 10, int(parts[4]) / 10, int(parts[5])
                s = self.n - 1 - age                     # sample number of the peak
                self.beats.append((s, hr, ibi, rmssd))
                if ibi:
                    self.hr_t.append(s); self.hr.append(hr)
            elif line.startswith("#") or "PART_ID" in line or "MAX30102" in line or "PPG" in line:
                print(line.strip())

    def rate(self):
        a = self.arrivals
        if len(a) < 200 or a[-1] == a[0]:
            return None
        return (len(a) - 1) / (a[-1] - a[0])


def reader_serial(port, baud, stream, log):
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
            stream.feed(line)


def reader_replay(path, stream, realtime):
    for line in Path(path).read_text().splitlines():
        stream.feed(line)
        if realtime and line.startswith("P,"):
            time.sleep(1 / FS)


def make_figure(window_s):
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(3, 1, figsize=(11, 7), sharex=True)
    l_ir, = ax[0].plot([], [], lw=0.8, label="IR")
    ax0r = ax[0].twinx()
    l_red, = ax0r.plot([], [], lw=0.8, color="tab:red", alpha=0.6, label="red")
    ax[0].set_ylabel("IR (counts)"); ax0r.set_ylabel("red (counts)")
    ax[0].legend(handles=[l_ir, l_red], loc="upper left")
    l_f, = ax[1].plot([], [], lw=0.8)
    l_b, = ax[1].plot([], [], "rv", ms=5, label="MCU beat")
    ax[1].set_ylabel("IR band-passed"); ax[1].legend(loc="lower left")
    l_hr, = ax[2].plot([], [], ".-")
    ax[2].set_ylabel("HR (bpm)"); ax[2].set_xlabel("time (s)")
    txt = ax[2].text(0.01, 0.95, "", transform=ax[2].transAxes, va="top", family="monospace")
    fig.tight_layout()
    return fig, (ax, ax0r, l_ir, l_red, l_f, l_b, l_hr, txt, window_s)


def update(stream, h, full=False):
    ax, ax0r, l_ir, l_red, l_f, l_b, l_hr, txt, window_s = h
    with lock:
        if not stream.t:
            return
        tn = np.array(stream.t)
        t = tn / FS
        ir, red, filt = np.array(stream.ir), np.array(stream.red), np.array(stream.filt)
        beats = list(stream.beats)
        hr_t, hr = np.array(stream.hr_t) / FS, np.array(stream.hr)
        rate, n = stream.rate(), stream.n
    t1 = t[-1]
    t0 = t[0] if full else max(t[0], t1 - window_s)
    sel = t >= t0
    l_ir.set_data(t, ir); l_red.set_data(t, red); l_f.set_data(t, filt)
    bt = np.array([b[0] for b in beats if b[0] / FS >= t0], dtype=int)
    if len(bt):
        l_b.set_data(bt / FS, filt[np.searchsorted(tn, bt).clip(0, len(filt) - 1)])
    else:
        l_b.set_data([], [])
    l_hr.set_data(hr_t, hr)
    for a, y in ((ax[0], ir[sel]), (ax0r, red[sel]), (ax[1], filt[sel])):
        if len(y):
            lo, hi = float(y.min()), float(y.max())
            pad = max(1.0, 0.1 * (hi - lo))
            a.set_ylim(lo - pad, hi + pad)
    hsel = hr[hr_t >= t0] if len(hr) else hr
    ax[2].set_ylim((hsel.min() - 10, hsel.max() + 10) if len(hsel) else (40, 160))
    ax[0].set_xlim(t0, max(t1, t0 + 1))
    title = f"{n} samples"
    if rate and not full:
        title += f"   sample rate {rate:.1f} Hz (want 100)"
    ax[0].set_title(title)
    if beats:
        _, hr_now, ibi, rmssd = beats[-1]
        txt.set_text(f"HR {hr_now:5.1f} bpm   IBI {ibi:4d} ms   RMSSD {rmssd:5.1f} ms")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", nargs="?", help="serial port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--log", help="save every received line to this file")
    ap.add_argument("--replay", help="play back a saved log instead of a port")
    ap.add_argument("--snapshot", help="with --replay: save a PNG of the whole log and exit")
    ap.add_argument("--window", type=float, default=8, help="seconds shown (default 8)")
    a = ap.parse_args()
    if not a.port and not a.replay:
        ap.error("give a PORT or --replay LOG")

    if a.snapshot:
        import matplotlib
        matplotlib.use("Agg")
        stream = Stream(keep=10**7)
        reader_replay(a.replay, stream, realtime=False)
        fig, h = make_figure(a.window)
        update(stream, h, full=True)
        fig.tight_layout()
        fig.savefig(a.snapshot, dpi=110)
        print(f"saved {a.snapshot}")
        return

    import matplotlib.pyplot as plt
    from matplotlib.animation import FuncAnimation
    stream = Stream(keep=int(a.window * FS) + 50)
    log = open(a.log, "w") if a.log else None
    if a.replay:
        th = threading.Thread(target=reader_replay, args=(a.replay, stream, True), daemon=True)
    else:
        th = threading.Thread(target=reader_serial, args=(a.port, a.baud, stream, log), daemon=True)
    th.start()
    fig, h = make_figure(a.window)
    anim = FuncAnimation(fig, lambda _: update(stream, h), interval=100, cache_frame_data=False)  # noqa: F841
    try:
        plt.show()
    finally:
        if log:
            log.close()


if __name__ == "__main__":
    main()
