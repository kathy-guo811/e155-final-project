// SESSION.h
// Kathy Guo
// 12/5/2026
//
// Session flow and buttons (task 4B).
//
//   IDLE --Start--> CALIBRATE (30 s) --> QUESTION (60 s) --> DONE --Start--> CALIBRATE ...
//     ^                  |                    |                |
//     +------Reset-------+--------------------+----------------+
//
//   Start is ignored while calibrating or questioning (Reset aborts a run).
//   Reset from any state goes back to IDLE; main.c clears the baselines.
//
// sessionStep() is called once per 10 ms loop pass and returns what changed,
// so main.c does the hardware side (CAL pin, screen, prints) in one place.
//
// Buttons: buttonPressed() debounces one active-low button read once per
// pass. It needs BUTTON_STABLE equal reads in a row before it believes a new
// level, and returns 1 once per press (on the falling edge).
//
// No hardware access, so this builds on a laptop too (mcu/test/test_session.c).

#ifndef SESSION_H
#define SESSION_H

#include <stdint.h>

///////////////////////////////////////////////////////////////////////////////
// Constants
///////////////////////////////////////////////////////////////////////////////

#define SESSION_TICK_MS        10                         // one loop pass
#define SESSION_CAL_TICKS      (30 * 1000 / SESSION_TICK_MS)   // 30 s
#define SESSION_QUESTION_TICKS (60 * 1000 / SESSION_TICK_MS)   // 1 min
#define BUTTON_STABLE          3                          // 3 passes = 30 ms debounce

///////////////////////////////////////////////////////////////////////////////
// Types
///////////////////////////////////////////////////////////////////////////////

typedef enum {
    SESSION_IDLE,        // waiting for Start
    SESSION_CALIBRATE,   // 30 s resting baseline
    SESSION_QUESTION,    // 1 min questioning, score is live
    SESSION_DONE         // finished, score frozen until Start or Reset
} SessionState;

typedef enum {
    SESSION_EV_NONE,
    SESSION_EV_CAL_START,       // entered CALIBRATE
    SESSION_EV_QUESTION_START,  // entered QUESTION (calibration finished)
    SESSION_EV_DONE,            // entered DONE (questioning finished)
    SESSION_EV_RESET            // entered IDLE from Reset
} SessionEvent;

typedef struct {
    SessionState state;
    uint32_t     ticks;      // passes spent in the current state
} Session;

typedef struct {
    uint8_t level;           // debounced level (1 = released, pull-up)
    uint8_t count;           // equal raw reads in a row that differ from level
} Button;

///////////////////////////////////////////////////////////////////////////////
// Function prototypes
///////////////////////////////////////////////////////////////////////////////

/* Starts in IDLE. */
void sessionInit(Session *s);

/* One 10 ms pass. start / reset are 1 on the pass a button was pressed.
 * Reset wins if both are pressed on the same pass.
 *    -- return: the event for the state just entered, or SESSION_EV_NONE */
SessionEvent sessionStep(Session *s, int start, int reset);

/* Seconds left in CALIBRATE or QUESTION, rounded up (30 at the start of
 * calibration, 1 in its last second). 0 in IDLE and DONE. */
int sessionSecondsLeft(const Session *s);

/* Starts released. */
void buttonInit(Button *b);

/* raw: the pin read this pass (0 = pressed, active low).
 *    -- return: 1 on the pass the debounced level goes from released to pressed */
int buttonPressed(Button *b, int raw);

#endif
