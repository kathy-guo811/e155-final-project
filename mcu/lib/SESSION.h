// SESSION.h
// Kathy Guo
// 12/5/2026 (2 min questioning in 6 question slots and per-question
//            responses added 12/8/2026 by Ishita Raje)
//
// Session flow and buttons (task 4B).
//
//   IDLE --Start--> CALIBRATE (30 s) --> QUESTION (2 min) --> DONE --Start--> CALIBRATE ...
//     ^                  |                    |                 |
//     +------Reset-------+--------------------+-----------------+
//
//   Start is ignored while calibrating or questioning (Reset aborts a run).
//   Reset from any state goes back to IDLE; main.c clears the baselines.
//
// QUESTION is split into SESSION_NUM_Q slots of 20 s. Question 1 is a
// warm-up (people react to the first question whatever it is), questions
// 2..6 are the real ones. SESSION_EV_QUESTION_START starts question 1 and
// SESSION_EV_NEXT_QUESTION starts each of questions 2..6.
//
// sessionStep() is called once per 10 ms loop pass and returns what changed,
// so main.c does the hardware side (CAL pin, screen, prints) in one place.
//
// Buttons: buttonPressed() debounces one active-low button read once per
// pass. It needs BUTTON_STABLE equal reads in a row before it believes a new
// level, and returns 1 once per press (on the falling edge).
//
// Responses: for each question, the filtered GSR when the question was asked
// (start) and the highest and lowest filtered GSR from RESP_WIN_START to
// RESP_WIN_END after it. The response is whichever of (highest - start) and
// (lowest - start) is bigger, as a percent of start, so a drop is negative.
//
// No hardware access, so this builds on a laptop too (mcu/test/test_session.c).

#ifndef SESSION_H
#define SESSION_H

#include <stdint.h>

///////////////////////////////////////////////////////////////////////////////
// Constants
///////////////////////////////////////////////////////////////////////////////

#define SESSION_TICK_MS        10                         // one loop pass
#define SESSION_CAL_TICKS      (30 * 1000 / SESSION_TICK_MS)    // 30 s
#define SESSION_QUESTION_TICKS (120 * 1000 / SESSION_TICK_MS)   // 2 min
#define SESSION_NUM_Q          6                          // warm-up + 5 questions
#define SESSION_SLOT_TICKS     (SESSION_QUESTION_TICKS / SESSION_NUM_Q)   // 20 s each
#define BUTTON_STABLE          3                          // 3 passes = 30 ms debounce

// Response window, in passes after the question starts (SCRs start 1-5 s
// after a question and peak a few seconds later)
#define RESP_WIN_START         (1 * 1000 / SESSION_TICK_MS)     // 1 s
#define RESP_WIN_END           (10 * 1000 / SESSION_TICK_MS)    // 10 s

// The biggest response must be at least NUM/DEN times the runner-up
// (5/4 = 25 % bigger), otherwise the result is "too close"
#define RESP_LEAD_NUM          5
#define RESP_LEAD_DEN          4

// respBiggest() results that are not a question index
#define RESP_TOO_CLOSE         (-1)
#define RESP_NO_WINNER         (-2)     // no question went up

///////////////////////////////////////////////////////////////////////////////
// Types
///////////////////////////////////////////////////////////////////////////////

typedef enum {
    SESSION_IDLE,        // waiting for Start
    SESSION_CALIBRATE,   // 30 s resting baseline
    SESSION_QUESTION,    // 2 min questioning, score is live
    SESSION_DONE         // finished, score frozen until Start or Reset
} SessionState;

typedef enum {
    SESSION_EV_NONE,
    SESSION_EV_CAL_START,       // entered CALIBRATE
    SESSION_EV_QUESTION_START,  // entered QUESTION (calibration finished), question 1
    SESSION_EV_NEXT_QUESTION,   // questions 2..6 start (still in QUESTION)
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

typedef struct {
    int16_t start;           // filtered GSR when the question was asked, 0 = none
    int16_t hi, lo;          // highest / lowest filtered GSR in the window
    int     have;            // 1 once a sample landed in the window
} QResp;

typedef struct {
    QResp q[SESSION_NUM_Q];
    int   cur;               // question being measured (0..5), -1 = none
} Responses;

///////////////////////////////////////////////////////////////////////////////
// Function prototypes
///////////////////////////////////////////////////////////////////////////////

/* Starts in IDLE. */
void sessionInit(Session *s);

/* One 10 ms pass. start / reset are 1 on the pass a button was pressed.
 * Reset wins if both are pressed on the same pass.
 *    -- return: the event for what just started, or SESSION_EV_NONE */
SessionEvent sessionStep(Session *s, int start, int reset);

/* Seconds left in CALIBRATE or QUESTION, rounded up (30 at the start of
 * calibration, 1 in its last second). 0 in IDLE and DONE. */
int sessionSecondsLeft(const Session *s);

/* Question number 1..SESSION_NUM_Q while questioning, 0 otherwise. */
int sessionQuestion(const Session *s);

/* Seconds left in the current question slot (20 down to 1), 0 when not
 * questioning. */
int sessionSlotSecondsLeft(const Session *s);

/* Starts released. */
void buttonInit(Button *b);

/* raw: the pin read this pass (0 = pressed, active low).
 *    -- return: 1 on the pass the debounced level goes from released to pressed */
int buttonPressed(Button *b, int raw);

/* Clears every question. Call when questioning starts. */
void respReset(Responses *r);

/* Question i (0..5) was just asked. level = the latest filtered GSR, or 0 if
 * there is no GSR yet (that question is then left out). */
void respStart(Responses *r, int i, int16_t level);

/* Each new filtered GSR sample while questioning. slotTicks = passes since
 * the current question started (sess.ticks % SESSION_SLOT_TICKS). */
void respSample(Responses *r, int16_t filtered, uint32_t slotTicks);

/* Response of question i as a whole percent of its start level.
 *    -- return: 1 and *pct set, or 0 if that question has no data */
int respPercent(const Responses *r, int i, int *pct);

/* The real question (1..5, never the warm-up 0) with the biggest response.
 *    -- return: its index, RESP_TOO_CLOSE, or RESP_NO_WINNER */
int respBiggest(const Responses *r);

#endif
