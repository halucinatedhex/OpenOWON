/* When the meter switches itself off (B48): after an idle time, on an empty
 * cell, or when asked (Utility -> POWER OFF, SYST:SETT power_off).
 *
 * Stock V4.x does it by switching PA12's pull from down to up; the ATtiny202
 * power controller presumably cuts PWR_EN when it sees that
 * (docs/firmware-versions.md). The board does the switching
 * (platform_t.power_off); this is only the decision, pure, host-tested.
 *
 * Every automatic power-off is announced for PWR_WARN_MS first. A key
 * during an idle warning keeps the meter on; so does a command (a program
 * is using it). An empty cell is only put off by a key, and only for
 * PWR_SNOOZE_MS: a program polling the meter must not run the cell flat.
 * If the meter is still running PWR_TAKE_MS after asking, the board's
 * request is withdrawn and nothing automatic is tried again until power-on
 * (a board where PA12 is not the power line keeps working as before).
 */
#ifndef APP_POWER_H
#define APP_POWER_H

#include <stdbool.h>
#include <stdint.h>

#define PWR_WARN_MS       30000u    /* the warning before an automatic power-off */
#define PWR_TAKE_MS        3000u    /* still running this long after asking: it didn't take */
#define PWR_LOW_MV         3200     /* an empty cell (the gauge's 0% is 3.30 V) ... */
#define PWR_LOW_HOLD_MS   60000u    /* ... below this for a minute: a load step is not empty */
#define PWR_SNOOZE_MS    300000u    /* a key during an empty-cell warning: 5 minutes more */

#define PWR_NAUTO 6
extern const uint8_t pwr_auto_min[PWR_NAUTO];       /* AUTO OFF steps, minutes; 0 = never */

typedef enum { PWR_ON = 0, PWR_WARN_IDLE, PWR_WARN_BATT, PWR_ASKED, PWR_GOING, PWR_FAILED } pwr_state_t;
typedef enum { PWR_WHY_NONE = 0, PWR_WHY_IDLE, PWR_WHY_BATT, PWR_WHY_ASKED } pwr_why_t;
typedef enum { PWR_ACT_NONE = 0, PWR_ACT_OFF, PWR_ACT_RELEASE } pwr_act_t;

typedef struct {
    pwr_state_t st;
    pwr_why_t   why;
    uint32_t    since;          /* when st was entered */
    bool        low;            /* the cell has read empty since low_at */
    uint32_t    low_at;
    bool        snoozed;        /* a key put off the empty-cell warning until snooze_until */
    uint32_t    snooze_until;
} pwr_t;

typedef struct {
    uint32_t now;               /* ms */
    uint32_t idle_ms;           /* since the last key or command */
    bool     busy;              /* recording: no idle power-off */
    uint8_t  auto_min;          /* AUTO OFF, minutes; 0 = never */
    bool     low_batt_on;       /* LOW BATT OFF */
    int      batt_mv;           /* the cell, -1 when unknown or there is none */
    bool     can;               /* the board can switch itself off */
} pwr_in_t;

void      pwr_init(pwr_t *p);
/* Once a step: what to do to the board now. */
pwr_act_t pwr_step(pwr_t *p, const pwr_in_t *in);
/* A key (key = true) or a command: ends an idle warning; a key also puts
 * off an empty-cell warning. Nothing while going off. */
void      pwr_activity(pwr_t *p, uint32_t now, bool key);
/* Off now, without a warning (the next step asks the board). */
void      pwr_request(pwr_t *p);
/* Seconds left of a warning, 0 when none. */
int       pwr_warn_left_s(const pwr_t *p, uint32_t now);

#endif
