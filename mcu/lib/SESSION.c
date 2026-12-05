// SESSION.c
// Kathy Guo
// 12/5/2026
//
// Session flow and buttons (task 4B). See SESSION.h.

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
