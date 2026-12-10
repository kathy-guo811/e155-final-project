// SESSION.c
// Kathy Guo
// 12/5/2026 (question slots and responses added 12/8/2026 by Ishita Raje)
//
// Session flow, buttons and per-question responses (task 4B). See SESSION.h.

#include "SESSION.h"

void sessionInit(Session *s) {
    s->state = SESSION_IDLE;
    s->ticks = 0;
}

static SessionEvent enter(Session *s, SessionState next, SessionEvent ev) {
    s->state = next;
    s->ticks = 0;
    return ev;
}

SessionEvent sessionStep(Session *s, int start, int reset) {
    if (reset) return enter(s, SESSION_IDLE, SESSION_EV_RESET);

    s->ticks++;
    switch (s->state) {
        case SESSION_IDLE:
        case SESSION_DONE:
            if (start) return enter(s, SESSION_CALIBRATE, SESSION_EV_CAL_START);
            break;
        case SESSION_CALIBRATE:
            if (s->ticks >= SESSION_CAL_TICKS)
                return enter(s, SESSION_QUESTION, SESSION_EV_QUESTION_START);
            break;
        case SESSION_QUESTION:
            if (s->ticks >= SESSION_QUESTION_TICKS)
                return enter(s, SESSION_DONE, SESSION_EV_DONE);
            if (s->ticks % SESSION_SLOT_TICKS == 0)      // 20 s, 40 s, ... 100 s
                return SESSION_EV_NEXT_QUESTION;
            break;
    }
    return SESSION_EV_NONE;
}

int sessionSecondsLeft(const Session *s) {
    uint32_t total;
    if      (s->state == SESSION_CALIBRATE) total = SESSION_CAL_TICKS;
    else if (s->state == SESSION_QUESTION)  total = SESSION_QUESTION_TICKS;
    else return 0;
    uint32_t perSec = 1000 / SESSION_TICK_MS;
    return (int) ((total - s->ticks + perSec - 1) / perSec);   // round up
}

int sessionQuestion(const Session *s) {
    if (s->state != SESSION_QUESTION) return 0;
    return (int) (s->ticks / SESSION_SLOT_TICKS) + 1;
}

int sessionSlotSecondsLeft(const Session *s) {
    if (s->state != SESSION_QUESTION) return 0;
    uint32_t perSec = 1000 / SESSION_TICK_MS;
    uint32_t left   = SESSION_SLOT_TICKS - s->ticks % SESSION_SLOT_TICKS;
    return (int) ((left + perSec - 1) / perSec);                // round up
}

void buttonInit(Button *b) {
    b->level = 1;
    b->count = 0;
}

int buttonPressed(Button *b, int raw) {
    raw = raw ? 1 : 0;
    if (raw == b->level) {          // agrees with what we believe: no change
        b->count = 0;
        return 0;
    }
    if (++b->count < BUTTON_STABLE) return 0;
    b->level = (uint8_t) raw;       // held long enough: accept the new level
    b->count = 0;
    return raw == 0;                // just went to pressed
}

///////////////////////////////////////////////////////////////////////////////
// Per-question responses
///////////////////////////////////////////////////////////////////////////////

void respReset(Responses *r) {
    for (int i = 0; i < SESSION_NUM_Q; i++) {
        r->q[i].start = 0;
        r->q[i].hi    = 0;
        r->q[i].lo    = 0;
        r->q[i].have  = 0;
    }
    r->cur = -1;
}

void respStart(Responses *r, int i, int16_t level) {
    if (i < 0 || i >= SESSION_NUM_Q) return;
    r->q[i].start = level;
    r->q[i].have  = 0;
    r->cur        = i;
}

void respSample(Responses *r, int16_t filtered, uint32_t slotTicks) {
    if (r->cur < 0) return;
    if (slotTicks < RESP_WIN_START || slotTicks > RESP_WIN_END) return;
    QResp *q = &r->q[r->cur];
    if (!q->have) {                 // first sample in the window
        q->hi   = filtered;
        q->lo   = filtered;
        q->have = 1;
    } else {
        if (filtered > q->hi) q->hi = filtered;
        if (filtered < q->lo) q->lo = filtered;
    }
}

int respPercent(const Responses *r, int i, int *pct) {
    const QResp *q = &r->q[i];
    if (!q->have || q->start <= 0) return 0;

    int32_t up   = (int32_t) q->hi - q->start;    // > 0 if it went up
    int32_t down = (int32_t) q->lo - q->start;    // < 0 if it went down
    int32_t d    = (up >= -down) ? up : down;     // the bigger change wins

    int32_t half = q->start / 2;                  // round to the nearest percent
    *pct = (int) ((d * 100 + (d >= 0 ? half : -half)) / q->start);
    return 1;
}

int respBiggest(const Responses *r) {
    int best = -1, bestPct = 0;
    int haveSecond = 0, secondPct = 0;

    for (int i = 1; i < SESSION_NUM_Q; i++) {     // start at 1: skip the warm-up
        int p;
        if (!respPercent(r, i, &p)) continue;
        if (best < 0 || p > bestPct) {            // new biggest; old one is now second
            if (best >= 0) { secondPct = bestPct; haveSecond = 1; }
            best    = i;
            bestPct = p;
        } else if (!haveSecond || p > secondPct) {
            secondPct  = p;
            haveSecond = 1;
        }
    }

    if (best < 0 || bestPct <= 0) return RESP_NO_WINNER;
    if (haveSecond && secondPct > 0 &&
        bestPct * RESP_LEAD_DEN < secondPct * RESP_LEAD_NUM) return RESP_TOO_CLOSE;
    return best;
}
