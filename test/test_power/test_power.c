/* lib/app/power.c: when the meter switches itself off (B48). */
#include <unity.h>

#include "power.h"

static pwr_t p;
static pwr_in_t in;

void setUp(void)
{
    pwr_init(&p);
    in = (pwr_in_t){ .now = 1000, .idle_ms = 0, .busy = false, .auto_min = 0,
                     .low_batt_on = true, .batt_mv = 3900, .can = true };
}
void tearDown(void) {}

/* Advance to `t`, a step every 100 ms, idle time growing with it unless
 * `active`. Returns the first action other than NONE (or NONE). */
static pwr_act_t run_to(uint32_t t, bool active)
{
    pwr_act_t first = PWR_ACT_NONE;
    while (in.now < t) {
        in.now += 100;
        in.idle_ms = active ? 0 : in.idle_ms + 100;
        pwr_act_t a = pwr_step(&p, &in);
        if (a != PWR_ACT_NONE && first == PWR_ACT_NONE) first = a;
    }
    return first;
}

static void test_never_by_default(void)
{
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(1000 + 3u * 3600u * 1000u, false));
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
}

static void test_idle_warns_30_s_before_the_limit_then_asks(void)
{
    in.auto_min = 5;
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(1000 + 270000 - 100, false));
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
    run_to(1000 + 270000, false);
    TEST_ASSERT_EQUAL(PWR_WARN_IDLE, p.st);
    TEST_ASSERT_EQUAL_INT(30, pwr_warn_left_s(&p, in.now));
    TEST_ASSERT_EQUAL(PWR_ACT_OFF, run_to(1000 + 300000, false));   /* 5 min idle in all */
    TEST_ASSERT_EQUAL(PWR_GOING, p.st);
    TEST_ASSERT_EQUAL(PWR_WHY_IDLE, p.why);
}

static void test_a_key_during_the_warning_keeps_it_on(void)
{
    in.auto_min = 5;
    run_to(1000 + 280000, false);
    TEST_ASSERT_EQUAL(PWR_WARN_IDLE, p.st);
    pwr_activity(&p, in.now, true);
    in.idle_ms = 0;
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(in.now + 200000, false));  /* the count starts again */
}

static void test_a_command_during_the_idle_warning_keeps_it_on(void)
{
    in.auto_min = 5;
    run_to(1000 + 280000, false);
    pwr_activity(&p, in.now, false);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
}

static void test_a_recording_holds_off_the_idle_power_off(void)
{
    in.auto_min = 5;
    in.busy = true;
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(1000 + 3600000, false));
    in.busy = false;                        /* finished: idle long since, so warn now */
    run_to(in.now + 100, false);
    TEST_ASSERT_EQUAL(PWR_WARN_IDLE, p.st);
    in.busy = true;                         /* recording again: the warning goes */
    run_to(in.now + 100, false);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
}

static void test_an_empty_cell_warns_after_a_minute_low(void)
{
    in.batt_mv = PWR_LOW_MV - 1;            /* first read low at the first step, 1100 ms */
    run_to(1100 + PWR_LOW_HOLD_MS - 100, true);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
    run_to(1100 + PWR_LOW_HOLD_MS, true);
    TEST_ASSERT_EQUAL(PWR_WARN_BATT, p.st);
    TEST_ASSERT_EQUAL(PWR_ACT_OFF, run_to(in.now + PWR_WARN_MS, true));   /* commands don't stop it */
    TEST_ASSERT_EQUAL(PWR_WHY_BATT, p.why);
}

static void test_a_dip_below_the_limit_is_not_empty(void)
{
    in.batt_mv = PWR_LOW_MV - 50;
    run_to(1000 + 30000, true);
    in.batt_mv = PWR_LOW_MV + 10;           /* back up: the count starts again */
    run_to(in.now + 100, true);
    in.batt_mv = PWR_LOW_MV - 50;
    run_to(in.now + PWR_LOW_HOLD_MS - 200, true);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
}

static void test_a_command_does_not_snooze_an_empty_cell(void)
{
    in.batt_mv = PWR_LOW_MV - 100;
    run_to(1000 + PWR_LOW_HOLD_MS + 1000, true);
    TEST_ASSERT_EQUAL(PWR_WARN_BATT, p.st);
    pwr_activity(&p, in.now, false);
    TEST_ASSERT_EQUAL(PWR_WARN_BATT, p.st);
}

static void test_a_key_snoozes_an_empty_cell_for_5_minutes(void)
{
    in.batt_mv = PWR_LOW_MV - 100;
    run_to(1000 + PWR_LOW_HOLD_MS + 1000, true);
    pwr_activity(&p, in.now, true);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
    uint32_t t = in.now;
    run_to(t + PWR_SNOOZE_MS - 100, true);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
    run_to(t + PWR_SNOOZE_MS + 100, true);
    TEST_ASSERT_EQUAL(PWR_WARN_BATT, p.st);
}

static void test_charging_ends_the_battery_warning(void)
{
    in.batt_mv = PWR_LOW_MV - 100;
    run_to(1000 + PWR_LOW_HOLD_MS + 1000, true);
    in.batt_mv = 4100;
    run_to(in.now + 100, true);
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
}

static void test_no_cell_or_setting_off_never_cuts_for_the_battery(void)
{
    in.batt_mv = -1;                        /* no cell (XDM1041) or not measured */
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(1000 + 600000, true));
    in.batt_mv = 3000;
    in.low_batt_on = false;
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(in.now + 600000, true));
}

static void test_asked_goes_at_once(void)
{
    pwr_request(&p);
    TEST_ASSERT_EQUAL(PWR_ACT_OFF, pwr_step(&p, &in));
    TEST_ASSERT_EQUAL(PWR_WHY_ASKED, p.why);
}

static void test_still_running_after_asking_lets_go_and_stops_trying(void)
{
    in.auto_min = 5;
    TEST_ASSERT_EQUAL(PWR_ACT_OFF, run_to(1000 + 300000, false));
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(in.now + PWR_TAKE_MS - 100, false));
    TEST_ASSERT_EQUAL(PWR_ACT_RELEASE, run_to(in.now + 200, false));
    TEST_ASSERT_EQUAL(PWR_FAILED, p.st);
    in.batt_mv = 3000;                      /* no automatic tries after a failure */
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(in.now + 3600000, false));
    pwr_request(&p);                        /* but asking again tries again */
    TEST_ASSERT_EQUAL(PWR_ACT_OFF, pwr_step(&p, &in));
}

static void test_keys_while_going_change_nothing(void)
{
    pwr_request(&p);
    pwr_step(&p, &in);
    pwr_activity(&p, in.now, true);
    TEST_ASSERT_EQUAL(PWR_GOING, p.st);
}

static void test_a_board_that_cannot_does_nothing(void)
{
    in.can = false;
    in.auto_min = 5;
    in.batt_mv = 3000;
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, run_to(1000 + 3600000, false));
    pwr_request(&p);
    TEST_ASSERT_EQUAL(PWR_ACT_NONE, pwr_step(&p, &in));
    TEST_ASSERT_EQUAL(PWR_ON, p.st);
}

static void test_the_setting_steps(void)
{
    TEST_ASSERT_EQUAL_UINT8(0, pwr_auto_min[0]);
    TEST_ASSERT_EQUAL_UINT8(60, pwr_auto_min[PWR_NAUTO - 1]);
    for (int i = 1; i < PWR_NAUTO; i++) TEST_ASSERT_TRUE(pwr_auto_min[i] > pwr_auto_min[i - 1]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_never_by_default);
    RUN_TEST(test_idle_warns_30_s_before_the_limit_then_asks);
    RUN_TEST(test_a_key_during_the_warning_keeps_it_on);
    RUN_TEST(test_a_command_during_the_idle_warning_keeps_it_on);
    RUN_TEST(test_a_recording_holds_off_the_idle_power_off);
    RUN_TEST(test_an_empty_cell_warns_after_a_minute_low);
    RUN_TEST(test_a_dip_below_the_limit_is_not_empty);
    RUN_TEST(test_a_command_does_not_snooze_an_empty_cell);
    RUN_TEST(test_a_key_snoozes_an_empty_cell_for_5_minutes);
    RUN_TEST(test_charging_ends_the_battery_warning);
    RUN_TEST(test_no_cell_or_setting_off_never_cuts_for_the_battery);
    RUN_TEST(test_asked_goes_at_once);
    RUN_TEST(test_still_running_after_asking_lets_go_and_stops_trying);
    RUN_TEST(test_keys_while_going_change_nothing);
    RUN_TEST(test_a_board_that_cannot_does_nothing);
    RUN_TEST(test_the_setting_steps);
    return UNITY_END();
}
