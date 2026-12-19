/*
 * Host-side integration tests for the real roba_scroll input processor.
 *
 * The processor source is compiled in this translation unit with minimal
 * Zephyr/ZMK shims (tests/stubs) and a deterministic virtual clock/work
 * queue.  The same test binary is built with
 * CONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0 and =1.
 *
 * SPDX-License-Identifier: MIT
 */

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "roba_test_dt.h"
#include "zmk/pointing/resolution_multipliers.h"

/* Compile the real driver source directly so static state helpers and the
 * exact same code paths as firmware are exercised. */
#include "../src/input_processor_roba_scroll.c"

/* ------------------------------------------------------------------ */
/* Deterministic host platform                                         */
/* ------------------------------------------------------------------ */

#define TEST_MAX_WORKS 4
#define TEST_MAX_REPORTS 512

struct test_report {
    int64_t t_ms;
    int16_t x;
    int16_t y;
};

static int64_t test_now;
static struct k_work *test_works[TEST_MAX_WORKS];
static int test_work_count;
static int64_t test_work_seq;

static uint32_t test_layer_mask = (1u << 0) | (1u << P_layer);
static uint32_t test_explicit_mods;
static int16_t test_hid_scroll_x;
static int16_t test_hid_scroll_y;
static struct test_report test_reports[TEST_MAX_REPORTS];
static int test_report_count;

static struct zmk_pointing_resolution_multipliers test_resolution = {15, 15};

static int test_checks;
static int test_failures;

#define CHECK_EQ(label, actual, expected) do {                          \
    long long _a = (long long)(actual);                                 \
    long long _e = (long long)(expected);                               \
    test_checks++;                                                      \
    if (_a != _e) {                                                     \
        fprintf(stderr, "FAIL %s: got %lld, expected %lld (%s:%d)\n",   \
                (label), _a, _e, __FILE__, __LINE__);                   \
        test_failures++;                                                \
    }                                                                   \
} while (0)

#define CHECK_TRUE(label, cond) do {                                    \
    test_checks++;                                                      \
    if (!(cond)) {                                                      \
        fprintf(stderr, "FAIL %s: expected true (%s:%d)\n",             \
                (label), __FILE__, __LINE__);                           \
        test_failures++;                                                \
    }                                                                   \
} while (0)

static void test_work_arm(struct k_work *work, int64_t delay_ms,
                          bool reschedule) {
    if (!reschedule && work->pending) return;
    work->due_ms = test_now + delay_ms;
    work->pending = 1;
    work->seq = (int)(++test_work_seq);
}

int64_t k_uptime_get(void) { return test_now; }

int k_work_init_delayable(struct k_work_delayable *dwork,
                          k_work_handler_t handler) {
    memset(&dwork->work, 0, sizeof(dwork->work));
    dwork->work.cb = handler;
    if (test_work_count < TEST_MAX_WORKS) {
        test_works[test_work_count++] = &dwork->work;
    }
    return 0;
}

int k_work_schedule(struct k_work_delayable *dwork, int64_t delay_ms) {
    test_work_arm(&dwork->work, delay_ms, false);
    return 0;
}

int k_work_reschedule(struct k_work_delayable *dwork, int64_t delay_ms) {
    test_work_arm(&dwork->work, delay_ms, true);
    return 0;
}

int k_work_cancel_delayable(struct k_work_delayable *dwork) {
    dwork->work.pending = 0;
    return 0;
}

bool zmk_keymap_layer_active(int layer) {
    if (layer == 0) return true;
    if (layer < 0 || layer >= 32) return false;
    return (test_layer_mask & (1u << layer)) != 0;
}

uint32_t zmk_hid_get_explicit_mods(void) { return test_explicit_mods; }

void zmk_hid_mouse_scroll_set(int16_t x, int16_t y) {
    test_hid_scroll_x = x;
    test_hid_scroll_y = y;
}

void zmk_hid_mouse_movement_set(int16_t x, int16_t y) {
    (void)x;
    (void)y;
}

void zmk_endpoints_send_mouse_report(void) {
    if (test_report_count < TEST_MAX_REPORTS) {
        struct test_report *r = &test_reports[test_report_count++];
        r->t_ms = test_now;
        r->x = test_hid_scroll_x;
        r->y = test_hid_scroll_y;
    }
}

struct zmk_pointing_resolution_multipliers
zmk_pointing_resolution_multipliers_get_current_profile(void) {
    return test_resolution;
}

/* Run all work items due at or before target time in virtual time order. */
static void test_advance_to(int64_t target) {
    if (target < test_now) return;
    for (;;) {
        struct k_work *best = NULL;
        for (int i = 0; i < test_work_count; i++) {
            struct k_work *w = test_works[i];
            if (!w->pending || w->due_ms > target) continue;
            if (best == NULL || w->due_ms < best->due_ms ||
                (w->due_ms == best->due_ms && w->seq < best->seq)) {
                best = w;
            }
        }
        if (best == NULL) break;
        if (best->due_ms > test_now) test_now = best->due_ms;
        best->pending = 0;
        if (best->cb != NULL) best->cb(best);
    }
    test_now = target;
}

static void test_reset(void) {
    test_now = 0;
    test_work_count = 0;
    test_work_seq = 0;
    test_layer_mask = (1u << 0) | (1u << P_layer);
    test_explicit_mods = 0;
    test_hid_scroll_x = 0;
    test_hid_scroll_y = 0;
    test_report_count = 0;
    test_resolution.wheel = 15;
    test_resolution.hor_wheel = 15;
    memset(test_reports, 0, sizeof(test_reports));
    roba_test_init_0();
}

static int test_feed(uint8_t type, uint16_t code, int32_t value,
                     uint8_t sync, struct input_event *out) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.dev = &roba_test_device_0;
    ev.type = type;
    ev.code = code;
    ev.value = value;
    ev.sync = sync;
    int rc = scroll_inertia_handle_event(&roba_test_device_0, &ev, 0, 0, NULL);
    if (out != NULL) *out = ev;
    return rc;
}

static int test_feed_wheel(int32_t value, uint8_t sync,
                           struct input_event *out) {
    return test_feed(INPUT_EV_REL, INPUT_REL_WHEEL, value, sync, out);
}

static int test_feed_hwheel(int32_t value, uint8_t sync,
                            struct input_event *out) {
    return test_feed(INPUT_EV_REL, INPUT_REL_HWHEEL, value, sync, out);
}

#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
static void test_send_layer_event(int layer, bool state) {
    struct zmk_layer_state_changed ev;
    memset(&ev, 0, sizeof(ev));
    ev.base.kind = ROBA_TEST_EV_LAYER_STATE_CHANGED;
    ev.layer = (uint8_t)layer;
    ev.state = state;
    scroll_inertia_layer_cb((const zmk_event_t *)&ev);
}

static void test_send_endpoint_event(void) {
    struct zmk_endpoint_changed ev;
    memset(&ev, 0, sizeof(ev));
    ev.base.kind = ROBA_TEST_EV_ENDPOINT_CHANGED;
    scroll_inertia_layer_cb((const zmk_event_t *)&ev);
}

/* Drive a release-only Y flick (invert-y turns negative wheel input into
 * positive internal velocity).  Events at 0,8,16,24,32 ms. */
static void test_flick_y(int32_t delta, int events, int64_t last_time) {
    for (int i = 0; i < events; i++) {
        int64_t t = (int64_t)i * 8;
        test_advance_to(t);
        struct input_event ev;
        test_feed_wheel(delta, i == events - 1 ? 1 : 0, &ev);
    }
    test_advance_to(last_time);
}
#endif

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

static void test_axis_lock_wait_preserves_sync(void) {
    printf("-- axis-lock WAIT preserves event sync\n");
    test_reset();
    struct input_event out;
    memset(&out, 0xAA, sizeof(out));
    int rc = test_feed_wheel(-5, 1, &out);
    CHECK_EQ("WAIT returns STOP", rc, ZMK_INPUT_PROC_STOP);
    CHECK_EQ("WAIT zeroes value", out.value, 0);
    CHECK_EQ("WAIT preserves sync=true", out.sync, 1);
    CHECK_EQ("WAIT stays idle", scroll_inertia_data_0.state, SS_IDLE);
    CHECK_EQ("WAIT locks nothing", scroll_inertia_data_0.axis_lock.direction,
             ROBA_AXIS_NONE);

    /* The second event completes selection and flushes retained movement. */
    rc = test_feed_wheel(-5, 1, &out);
    CHECK_EQ("selection returns CONTINUE", rc, ZMK_INPUT_PROC_CONTINUE);
    CHECK_EQ("selection sync preserved", out.sync, 1);
    CHECK_EQ("selected axis Y", scroll_inertia_data_0.axis_lock.direction,
             ROBA_AXIS_Y);
    CHECK_EQ("selection enters tracking", scroll_inertia_data_0.state,
             SS_TRACKING);
    CHECK_TRUE("selection velocity positive after invert",
               scroll_inertia_data_0.vel_y > 0);
}

static void test_zero_axis_keepalive_preserves_state(void) {
    printf("-- zero-axis keepalive preserves pending/sync\n");
    test_reset();
    struct input_event out;
    test_advance_to(0);
    test_feed_wheel(-5, 1, &out);  /* WAIT */
    test_feed_wheel(-5, 1, &out);  /* select Y, lock active until 175 ms */
    CHECK_EQ("locked Y", scroll_inertia_data_0.axis_lock.direction,
             ROBA_AXIS_Y);
    test_advance_to(8);
    int rc = test_feed_hwheel(7, 1, &out);  /* retained cross-axis X */
    CHECK_EQ("cross-axis retained WAIT", rc, ZMK_INPUT_PROC_STOP);
    CHECK_EQ("cross-axis WAIT sync", out.sync, 1);
    CHECK_EQ("cross pending retained",
             scroll_inertia_data_0.axis_lock.pending_x, 7);

    int32_t events_before =
        scroll_inertia_data_0.axis_lock.lock_events_remaining;
    int64_t expiry_before =
        scroll_inertia_data_0.axis_lock.lock_expires_at_ms;
    test_advance_to(16);
    rc = test_feed_hwheel(0, 1, &out);  /* zero axis keepalive */
    CHECK_EQ("keepalive returns CONTINUE", rc, ZMK_INPUT_PROC_CONTINUE);
    CHECK_EQ("keepalive sync preserved", out.sync, 1);
    CHECK_EQ("keepalive value zero", out.value, 0);
    CHECK_EQ("keepalive direction stays Y", out.code, INPUT_REL_WHEEL);
    CHECK_EQ("keepalive did not consume lock event guard",
             scroll_inertia_data_0.axis_lock.lock_events_remaining,
             events_before);
    CHECK_EQ("keepalive did not extend lock expiry",
             scroll_inertia_data_0.axis_lock.lock_expires_at_ms,
             expiry_before);
    CHECK_EQ("keepalive did not clear retained X",
             scroll_inertia_data_0.axis_lock.pending_x, 7);
}

static void test_release_only_coast_arming(void) {
    printf("-- release-only coast arming (decel-samples=0)\n");
    test_reset();
    struct input_event out;
    int32_t active_values[5] = {0};
    for (int i = 0; i < 5; i++) {
        test_advance_to((int64_t)i * 8);
        int rc = test_feed_wheel(-30, 1, &out);
        active_values[i] = out.value;
        if (i == 0) {
            CHECK_EQ("first event waits", rc, ZMK_INPUT_PROC_STOP);
        } else {
            CHECK_EQ("tracked event continues", rc, ZMK_INPUT_PROC_CONTINUE);
        }
    }
    CHECK_EQ("still tracking while moving", scroll_inertia_data_0.state,
             SS_TRACKING);
    CHECK_EQ("active output scaled", active_values[1], 4);
    CHECK_EQ("active steady output", active_values[4], 2);
    CHECK_TRUE("velocity above start", scroll_inertia_data_0.vel_y > 0);
    CHECK_TRUE("movement above move",
               scroll_inertia_data_0.total_movement >= 20);

    test_advance_to(55);
    CHECK_EQ("no coast before release gap", scroll_inertia_data_0.state,
             SS_TRACKING);
    CHECK_EQ("no HID report while tracking", test_report_count, 0);

    test_advance_to(56);  /* 24 ms after the last event at t=32 */
    CHECK_EQ("release arms coast", scroll_inertia_data_0.state, SS_COASTING);
    CHECK_EQ("no coast report at arm instant", test_report_count, 0);

    test_advance_to(64);
    CHECK_EQ("first coast tick emits", test_report_count, 1);
    CHECK_EQ("first coast report time", test_reports[0].t_ms, 64);
    CHECK_EQ("first coast report x", test_reports[0].x, 0);
    CHECK_EQ("first coast report y", test_reports[0].y, 1);

    test_advance_to(2000);
    CHECK_EQ("coast naturally returns idle", scroll_inertia_data_0.state,
             SS_IDLE);
    CHECK_EQ("no extra work pending after coast",
             scroll_inertia_data_0.inertia_tick_work.work.pending, 0);
}

static void test_timeout_at_uptime_zero(void) {
    printf("-- gesture/stale timeout at now_ms == 0\n");
    test_reset();
    struct input_event out;
    test_advance_to(0);
    test_feed_wheel(-5, 1, &out);  /* WAIT (no timestamp update) */
    test_feed_wheel(-5, 1, &out);  /* accepted at uptime 0 */
    CHECK_EQ("accepted event timestamp is zero",
             scroll_inertia_data_0.last_event_time, 0);
    CHECK_TRUE("timestamp validity tracked",
               scroll_inertia_data_0.last_event_valid);

    const struct scroll_inertia_config *cfg = &scroll_inertia_config_0;
    CHECK_EQ("gesture timeout at t=0", should_reset_on_timeout(
                 &scroll_inertia_data_0, cfg, 101), 1);

    /* Stale inertia compares against tick*2; must also work from t=0. */
    scroll_inertia_data_0.state = SS_COASTING;
    scroll_inertia_data_0.last_event_time = 0;
    scroll_inertia_data_0.last_event_valid = true;
    CHECK_EQ("stale inertia at t=0", should_reset_on_timeout(
                 &scroll_inertia_data_0, cfg, 17), 1);
    CHECK_EQ("stale inertia boundary", should_reset_on_timeout(
                 &scroll_inertia_data_0, cfg, 16), 0);

    test_reset();
    test_advance_to(0);
    test_feed_wheel(-5, 1, &out);
    test_feed_wheel(-5, 1, &out);
    test_advance_to(150);
    test_feed_wheel(-30, 1, &out);  /* late event resets tracking state */
    CHECK_EQ("late event starts fresh tracking count",
             scroll_inertia_data_0.tracking_count, 1);
}

static void test_extreme_raw_values_are_bounded(void) {
    printf("-- saturated/extreme raw input stays bounded\n");
    const struct scroll_inertia_config *cfg = &scroll_inertia_config_0;
    struct scroll_inertia_data data;
    memset(&data, 0, sizeof(data));
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = INPUT_EV_REL;
    ev.code = INPUT_REL_WHEEL;
    ev.value = INT32_MAX;

    handle_tracked_in_tracking(&data, cfg, &ev, INT32_MAX);
    CHECK_TRUE("positive extreme clamps velocity",
               data.vel_y == cfg->limit_fp);
    CHECK_EQ("positive extreme saturates movement",
             data.total_movement, INT32_MAX);
    handle_tracked_in_tracking(&data, cfg, &ev, INT32_MAX);
    CHECK_EQ("repeated positive movement stays saturated",
             data.total_movement, INT32_MAX);

    memset(&data, 0, sizeof(data));
    ev.value = INT32_MIN;
    handle_tracked_in_tracking(&data, cfg, &ev, INT32_MIN);
    CHECK_TRUE("negative extreme clamps velocity",
               data.vel_y == -cfg->limit_fp);
    CHECK_EQ("negative extreme saturates movement",
             data.total_movement, INT32_MAX);
    handle_tracked_in_tracking(&data, cfg, &ev, INT32_MIN);
    CHECK_EQ("repeated negative movement stays saturated",
             data.total_movement, INT32_MAX);
}

static void test_extreme_hid_events_stay_valid(void) {
    printf("-- INT16 extreme HID events stay valid\n");
    test_reset();
    struct input_event out;
    test_advance_to(0);
    test_feed_wheel(INT16_MIN, 1, &out);
    test_feed_wheel(INT16_MIN, 1, &out);
    CHECK_EQ("state tracking after extreme",
             scroll_inertia_data_0.state, SS_TRACKING);
    CHECK_TRUE("velocity clamped to limit",
               scroll_inertia_data_0.vel_y >= -scroll_inertia_config_0.limit_fp &&
               scroll_inertia_data_0.vel_y <= scroll_inertia_config_0.limit_fp);
    for (int i = 0; i < 64; i++) {
        test_advance_to(16 + (int64_t)i * 8);
        int32_t v = (i % 2 == 0) ? INT16_MAX : INT16_MIN;
        uint16_t code = (i % 3 == 0) ? INPUT_REL_HWHEEL : INPUT_REL_WHEEL;
        int rc = test_feed(INPUT_EV_REL, code, v, 1, &out);
        CHECK_TRUE("extreme event returns valid rc",
                   rc == ZMK_INPUT_PROC_CONTINUE ||
                   rc == ZMK_INPUT_PROC_STOP);
        CHECK_TRUE("velocity within limit after extreme",
                   scroll_inertia_data_0.vel_y >= -scroll_inertia_config_0.limit_fp &&
                   scroll_inertia_data_0.vel_y <= scroll_inertia_config_0.limit_fp);
    }
    test_advance_to(4000);
    CHECK_TRUE("extreme sequence settles to idle or tracking",
               scroll_inertia_data_0.state == SS_IDLE ||
               scroll_inertia_data_0.state == SS_TRACKING);
}

struct flick_capture {
    int32_t active[8];
    int active_count;
    int32_t coast_x[256];
    int32_t coast_y[256];
    int64_t coast_t[256];
    int coast_count;
    int64_t total_abs;
};

static void run_flick_capture(int32_t delta, struct flick_capture *cap) {
    memset(cap, 0, sizeof(*cap));
    test_reset();
    struct input_event out;
    for (int i = 0; i < 5; i++) {
        test_advance_to((int64_t)i * 8);
        int rc = test_feed_wheel(delta, i == 4 ? 1 : 0, &out);
        CHECK_TRUE("flick event rc valid",
                   rc == ZMK_INPUT_PROC_CONTINUE ||
                   rc == ZMK_INPUT_PROC_STOP);
        cap->active[cap->active_count++] = out.value;
    }
    /* Run through the coast and capture every emitted HID report. */
    int last_reports = 0;
    for (int64_t t = 40; t <= 3000; t += 8) {
        test_advance_to(t);
        while (last_reports < test_report_count) {
            const struct test_report *r = &test_reports[last_reports++];
            if (cap->coast_count < 256) {
                cap->coast_x[cap->coast_count] = r->x;
                cap->coast_y[cap->coast_count] = r->y;
                cap->coast_t[cap->coast_count] = r->t_ms;
                cap->coast_count++;
            }
            cap->total_abs += (r->x < 0 ? -(int64_t)r->x : r->x) +
                              (r->y < 0 ? -(int64_t)r->y : r->y);
        }
        if (scroll_inertia_data_0.state == SS_IDLE) break;
    }
    int32_t active_total = 0;
    for (int i = 0; i < cap->active_count; i++) active_total += cap->active[i];
    cap->total_abs += active_total < 0 ? -(int64_t)active_total
                                       : active_total;
}

static void test_negative_flick_is_exact_mirror(void) {
    printf("-- coast/active output mirrors for opposite directions\n");
    struct flick_capture pos;
    struct flick_capture neg;
    run_flick_capture(-30, &pos);  /* invert-y -> positive internal motion */
    run_flick_capture(30, &neg);
    CHECK_EQ("mirror active event count", pos.active_count, neg.active_count);
    for (int i = 0; i < pos.active_count; i++) {
        CHECK_EQ("mirror active output", neg.active[i], -pos.active[i]);
    }
    CHECK_TRUE("coast produced reports", pos.coast_count > 0);
    CHECK_EQ("mirror coast report count", neg.coast_count, pos.coast_count);
    int n = pos.coast_count < neg.coast_count ? pos.coast_count
                                              : neg.coast_count;
    for (int i = 0; i < n; i++) {
        CHECK_EQ("mirror coast x", neg.coast_x[i], -pos.coast_x[i]);
        CHECK_EQ("mirror coast y", neg.coast_y[i], -pos.coast_y[i]);
        CHECK_EQ("mirror coast time", neg.coast_t[i], pos.coast_t[i]);
    }
    CHECK_EQ("mirror total absolute distance", neg.total_abs, pos.total_abs);
    CHECK_TRUE("coast distance nonzero", pos.total_abs > 0);
}

/* Fill the coast state and advance one tick so smooth_rem_y becomes
 * nonzero, using the real tick path with wheel multiplier L=7 (P=8). */
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
static void prepare_coast_with_smooth_remainder(void) {
    test_reset();
    test_resolution.wheel = 7;
    test_resolution.hor_wheel = 7;
    test_flick_y(-30, 5, 32);
    test_advance_to(56);
    CHECK_EQ("prepared coasting", scroll_inertia_data_0.state, SS_COASTING);
    test_advance_to(64);
    CHECK_EQ("smooth coast remainder populated",
             scroll_inertia_data_0.smooth_rem_y, 8);
    CHECK_EQ("smooth scaled tick emits nothing yet", test_report_count, 0);
}
#endif

static void test_smooth_remainder_reset_on_idle(void) {
    printf("-- smooth remainder clears on to_idle\n");
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    prepare_coast_with_smooth_remainder();
    scroll_inertia_data_0.smooth_rem_x = 3;
    to_idle(&scroll_inertia_data_0);
    CHECK_EQ("idle state", scroll_inertia_data_0.state, SS_IDLE);
    CHECK_EQ("to_idle clears smooth_rem_y",
             scroll_inertia_data_0.smooth_rem_y, 0);
    CHECK_EQ("to_idle clears smooth_rem_x",
             scroll_inertia_data_0.smooth_rem_x, 0);
    CHECK_EQ("to_idle clears accum_y", scroll_inertia_data_0.accum_y, 0);
#else
    printf("   (skipped: smooth scrolling compiled out)\n");
#endif
}

static void test_smooth_remainder_reset_on_layer_off(void) {
    printf("-- smooth remainder clears on layer off\n");
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    prepare_coast_with_smooth_remainder();
    scroll_inertia_data_0.smooth_rem_x = 4;
    test_layer_mask &= ~(1u << P_layer);
    test_send_layer_event(P_layer, false);
    CHECK_EQ("layer off resets idle", scroll_inertia_data_0.state, SS_IDLE);
    CHECK_EQ("layer off clears smooth_rem_y",
             scroll_inertia_data_0.smooth_rem_y, 0);
    CHECK_EQ("layer off clears smooth_rem_x",
             scroll_inertia_data_0.smooth_rem_x, 0);
    CHECK_EQ("layer off clears velocity", scroll_inertia_data_0.vel_y, 0);
    CHECK_EQ("layer off resets axis lock",
             scroll_inertia_data_0.axis_lock.direction, ROBA_AXIS_NONE);
    CHECK_EQ("layer off cancels tick work",
             scroll_inertia_data_0.inertia_tick_work.work.pending, 0);

    /* A layer-on event must not disturb an active state. */
    test_layer_mask |= (1u << P_layer);
    struct input_event out;
    test_advance_to(100);
    test_feed_wheel(-5, 1, &out);
    test_feed_wheel(-5, 1, &out);
    CHECK_EQ("resumes tracking on layer", scroll_inertia_data_0.state,
             SS_TRACKING);
    test_send_layer_event(P_layer, true);
    CHECK_EQ("layer-on event leaves state intact",
             scroll_inertia_data_0.state, SS_TRACKING);
#else
    printf("   (skipped: smooth scrolling compiled out)\n");
#endif
}

static void test_smooth_remainder_reset_on_endpoint_change(void) {
    printf("-- smooth remainder clears on endpoint change\n");
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    prepare_coast_with_smooth_remainder();
    scroll_inertia_data_0.smooth_rem_x = -5;
    test_send_endpoint_event();
    CHECK_EQ("endpoint resets idle", scroll_inertia_data_0.state, SS_IDLE);
    CHECK_EQ("endpoint clears smooth_rem_y",
             scroll_inertia_data_0.smooth_rem_y, 0);
    CHECK_EQ("endpoint clears smooth_rem_x",
             scroll_inertia_data_0.smooth_rem_x, 0);
    CHECK_EQ("endpoint clears accum_y", scroll_inertia_data_0.accum_y, 0);
    CHECK_EQ("endpoint cancels tick work",
             scroll_inertia_data_0.inertia_tick_work.work.pending, 0);
#else
    printf("   (skipped: smooth scrolling compiled out)\n");
#endif
}

static void test_smooth_remainder_reset_on_reversal(void) {
    printf("-- smooth remainder clears on direction reversal\n");
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    const struct scroll_inertia_config *cfg = &scroll_inertia_config_0;
    struct scroll_inertia_data data;
    memset(&data, 0, sizeof(data));
    data.state = SS_COASTING;
    data.vel_y = -1000;
    data.vel_x = 500;
    data.smooth_rem_y = 7;
    data.smooth_rem_x = 5;
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = INPUT_EV_REL;
    ev.code = INPUT_REL_WHEEL;
    ev.value = 5;
    bool pass = handle_tracked_in_coasting_both(&data, cfg, &ev, 5);
    CHECK_TRUE("both-axis reverse passes event", pass);
    CHECK_EQ("reversed axis velocity cleared", data.vel_y, 0);
    CHECK_EQ("reversed axis smooth remainder cleared",
             data.smooth_rem_y, 0);
    CHECK_EQ("orthogonal axis keeps coasting", data.vel_x, 500);
    CHECK_EQ("orthogonal axis keeps smooth remainder",
             data.smooth_rem_x, 5);
    CHECK_EQ("still coasting on other axis", data.state, SS_COASTING);

    memset(&data, 0, sizeof(data));
    data.state = SS_COASTING;
    data.vel_y = -1000;
    data.smooth_rem_y = 6;
    ev.value = 5;
    pass = handle_tracked_in_coasting(&data, cfg, &ev, 5);
    CHECK_TRUE("single-axis reverse processed", pass);
    CHECK_EQ("single-axis reverse leaves coasting",
             data.state, SS_TRACKING);
    CHECK_EQ("single-axis reverse clears smooth remainder",
             data.smooth_rem_y, 0);
#else
    printf("   (skipped: smooth scrolling compiled out)\n");
#endif
}

int main(void) {
    printf("roba_scroll processor integration tests "
           "(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING=%d)\n",
           CONFIG_ZMK_POINTING_SMOOTH_SCROLLING);
    test_axis_lock_wait_preserves_sync();
    test_zero_axis_keepalive_preserves_state();
    test_release_only_coast_arming();
    test_timeout_at_uptime_zero();
    test_extreme_raw_values_are_bounded();
    test_extreme_hid_events_stay_valid();
    test_negative_flick_is_exact_mirror();
    test_smooth_remainder_reset_on_idle();
    test_smooth_remainder_reset_on_layer_off();
    test_smooth_remainder_reset_on_endpoint_change();
    test_smooth_remainder_reset_on_reversal();

    printf("\n%d/%d passed\n", test_checks - test_failures, test_checks);
    return test_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
