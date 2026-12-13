// test_ppg_proc.c
// Kathy Guo
// 11/29/2026
//
// Host test for PPG_PROC.c (task 2B). Reads one IR sample per line on stdin
// and prints a B line per beat, in the same format main.c prints over UART:
//   B,peak_index,ibi_ms,hr_bpm_x10,rmssd_ms_x10,age
// With -p it also prints a P,0,ir line per sample, so the output looks exactly
// like the MCU's UART stream in PPG_SYNTHETIC mode (for testing ppg_plot.py).
// See the Testing section of the README for how to run it.

#include <stdio.h>
#include <string.h>
#include "PPG_PROC.h"

int main(int argc, char **argv) {
    int printP = argc > 1 && strcmp(argv[1], "-p") == 0;
    PpgProc p;
    PpgBeat b;
    unsigned long raw;
    ppgReset(&p);
    while (scanf("%lu", &raw) == 1) {
        if (printP) printf("P,0,%lu\n", raw);
        if (ppgProcess(&p, (uint32_t) raw, &b)) {
            printf("B,%lu,%u,%d,%d,%lu\n", (unsigned long) b.idx, b.ibi_ms,
                   (int) (b.hr_bpm * 10 + 0.5f), (int) (ppgRmssd(&p) * 10 + 0.5f),
                   (unsigned long) (p.n - 1 - b.idx));
        }
    }
    printf("# RMSSD %.1f ms\n", ppgRmssd(&p));
    return 0;
}
