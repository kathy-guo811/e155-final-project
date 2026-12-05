// test_session.c
// Kathy Guo
// 12/5/2026
//
// Host test for SESSION.c and SCORE.c (tasks 4B and 4C). No input needed.
//   gcc -I../lib test_session.c ../lib/SESSION.c ../lib/SCORE.c -lm -o test_session
//   ./test_session
// Prints PASS/FAIL per check and the score once per second through a fake
// session: resting during calibration, then a stimulus at 20 s (HR +12 bpm,
// GSR delta +400 codes, two SCRs) that fades out by 40 s.

#include <stdio.h>
#include "SESSION.h"
#include "SCORE.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) fails++;
}

static void testButton(void) {
    Button b;
    buttonInit(&b);
    // bounce: 0 1 0 1 then held low
    int seq[] = {0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1};
    int presses = 0, pressAt = -1;
    for (int i = 0; i < (int) (sizeof seq / sizeof seq[0]); i++)
        if (buttonPressed(&b, seq[i])) { presses++; pressAt = i; }
    check(presses == 1, "button: bouncy press counts once");
    check(pressAt == 6, "button: press accepted after 3 stable reads");
}

static void testSession(void) {
    Session s;
    sessionInit(&s);
    check(sessionStep(&s, 0, 0) == SESSION_EV_NONE && s.state == SESSION_IDLE,
          "session: idles without Start");
    check(sessionStep(&s, 1, 0) == SESSION_EV_CAL_START, "session: Start -> calibrate");
    check(sessionSecondsLeft(&s) == 30, "session: countdown starts at 30 s");

    int calTicks = 0;
    SessionEvent ev;
    do { ev = sessionStep(&s, 1, 0); calTicks++; } while (ev == SESSION_EV_NONE);
    check(ev == SESSION_EV_QUESTION_START && calTicks == SESSION_CAL_TICKS,
          "session: calibration lasts 30 s, Start ignored meanwhile");
    check(sessionSecondsLeft(&s) == 60, "session: questioning countdown 60 s");

    int qTicks = 0;
    do { ev = sessionStep(&s, 0, 0); qTicks++; } while (ev == SESSION_EV_NONE);
    check(ev == SESSION_EV_DONE && qTicks == SESSION_QUESTION_TICKS,
          "session: questioning lasts 1 min");

    check(sessionStep(&s, 1, 0) == SESSION_EV_CAL_START, "session: Start from DONE recalibrates");
    for (int i = 0; i < 500; i++) sessionStep(&s, 0, 0);
    check(sessionStep(&s, 1, 1) == SESSION_EV_RESET && s.state == SESSION_IDLE,
          "session: Reset wins and aborts calibration");
}

static void testScore(void) {
    Score sc;
    scoreReset(&sc);

    // 30 s calibration: HR ~70 +/- 1, RMSSD 40, GSR noise +/- 10 codes
    for (int t = 0; t < 3000; t++) {
        if (t % 86 == 0) scoreBeat(&sc, 70.0f + ((t / 86) % 3 - 1), 40.0f);
        if (t % 3 == 0)  scoreGsr(&sc, (int16_t) (1000 + (t % 7) * 3 - 9), 0, 5, 0);
        int v = scoreTick(&sc);
        if (t == 2999) check(v == -1, "score: -1 while calibrating");
    }
    scoreEndCal(&sc);
    check(sc.hrOk && sc.rmOk && sc.gsrOk, "score: all baselines valid");
    check(sc.gsrRange == SCORE_GSR_MIN_RANGE, "score: GSR range floored at 400 codes");

    int at10 = -1, peak = -1, at55 = -1;
    uint8_t scr = 5;
    for (int t = 0; t < 6000; t++) {
        float  stim = 0;
        if (t >= 2000 && t < 4000) stim = (t < 3000) ? 1.0f : (4000 - t) / 1000.0f;
        if (t % 86 == 0) scoreBeat(&sc, 70.0f + 12.0f * stim, 40.0f - 20.0f * stim);
        if (t == 2100 || t == 2300) scr++;              // two SCRs
        if (t % 3 == 0) scoreGsr(&sc, (int16_t) (1000 + 400 * stim), (int16_t) (400 * stim),
                                 scr, 400);
        int v = scoreTick(&sc);
        if (t % 100 == 0) printf("  t=%2d s score=%3d\n", t / 100, v);
        if (t == 1000) at10 = v;
        if (t == 5500) at55 = v;
        if (v > peak) peak = v;
    }
    check(at10 >= 0 && at10 <= 5, "score: near 0 at rest");
    check(peak >= 80, "score: high during the stimulus");
    check(at55 <= 10, "score: back down after the stimulus");
    check(sc.scrEvents == 2, "score: counted 2 SCR events");

    // finger off and no FPGA: drops to -1 after the stale timeouts
    scoreNoFinger(&sc);
    int v = 0;
    for (int t = 0; t < 200; t++) v = scoreTick(&sc);
    check(v == -1, "score: -1 with no inputs");
}

int main(void) {
    testButton();
    testSession();
    testScore();
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
