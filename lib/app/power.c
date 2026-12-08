/* See power.h. */
#include "power.h"

/* Not time-critical: size over speed (the meter build is -O2, and the image
 * must fit 18 bootloader packs; linker/app.ld). */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("Os")
#endif

const uint8_t pwr_auto_min[PWR_NAUTO] = { 0, 5, 10, 15, 30, 60 };

static void enter(pwr_t *p, pwr_state_t st, uint32_t now)
{
    p->st = st;
    p->since = now;
}

void pwr_init(pwr_t *p)
{
    *p = (pwr_t){ 0 };
}

void pwr_request(pwr_t *p)
{
    if (p->st != PWR_GOING) p->st = PWR_ASKED;
}

void pwr_activity(pwr_t *p, uint32_t now, bool key)
{
    if (p->st == PWR_WARN_IDLE) enter(p, PWR_ON, now);
    else if (p->st == PWR_WARN_BATT && key) {
        enter(p, PWR_ON, now);
        p->snoozed = true;
        p->snooze_until = now + PWR_SNOOZE_MS;
    }
}

int pwr_warn_left_s(const pwr_t *p, uint32_t now)
{
    if (p->st != PWR_WARN_IDLE && p->st != PWR_WARN_BATT) return 0;
    uint32_t gone = now - p->since;
    return gone >= PWR_WARN_MS ? 0 : (int)((PWR_WARN_MS - gone + 999u) / 1000u);
}

pwr_act_t pwr_step(pwr_t *p, const pwr_in_t *in)
{
    uint32_t now = in->now;
    if (!in->can) {                                  /* nothing to switch: stay on */
        if (p->st != PWR_ON) enter(p, PWR_ON, now);
        return PWR_ACT_NONE;
    }
    bool empty = in->low_batt_on && in->batt_mv >= 0 && in->batt_mv < PWR_LOW_MV;
    if (!empty) p->low = false;
    else if (!p->low) { p->low = true; p->low_at = now; }
    bool batt_due = empty && now - p->low_at >= PWR_LOW_HOLD_MS &&
                    (!p->snoozed || (int32_t)(now - p->snooze_until) >= 0);
    uint32_t limit = in->auto_min * 60000u;
    bool idle_due = limit && !in->busy && in->idle_ms + PWR_WARN_MS >= limit;

    switch (p->st) {
    case PWR_ON:
        if (batt_due) { p->snoozed = false; enter(p, PWR_WARN_BATT, now); }
        else if (idle_due) enter(p, PWR_WARN_IDLE, now);
        return PWR_ACT_NONE;
    case PWR_WARN_IDLE:
        if (batt_due) { enter(p, PWR_WARN_BATT, now); return PWR_ACT_NONE; }
        if (!idle_due) { enter(p, PWR_ON, now); return PWR_ACT_NONE; }
        break;
    case PWR_WARN_BATT:
        if (!empty) { enter(p, PWR_ON, now); return PWR_ACT_NONE; }   /* charging */
        break;
    case PWR_ASKED:
        p->why = PWR_WHY_ASKED;
        enter(p, PWR_GOING, now);
        return PWR_ACT_OFF;
    case PWR_GOING:
        if (now - p->since >= PWR_TAKE_MS) { enter(p, PWR_FAILED, now); return PWR_ACT_RELEASE; }
        return PWR_ACT_NONE;
    case PWR_FAILED:
    default:
        return PWR_ACT_NONE;
    }
    if (now - p->since < PWR_WARN_MS) return PWR_ACT_NONE;
    p->why = p->st == PWR_WARN_BATT ? PWR_WHY_BATT : PWR_WHY_IDLE;
    enter(p, PWR_GOING, now);
    return PWR_ACT_OFF;
}
