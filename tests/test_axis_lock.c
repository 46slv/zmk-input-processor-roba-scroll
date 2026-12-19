#include <assert.h>
#include <stdio.h>
#include "../src/roba_axis_lock.h"

static const struct roba_axis_lock_config cfg = {
    .x_ratio_num = 5,
    .x_ratio_den = 8,
    .y_ratio_num = 1,
    .y_ratio_den = 1,
    .require_events = 2,
    .immediate_threshold = 200,
    .lock_ms = 175,
    .lock_events = 8,
    .idle_reset_ms = 175,
    .switch_threshold = 1,
    .mode = 0,
};

static const struct roba_axis_lock_config angular_cfg = {
    .x_ratio_num = 5,
    .x_ratio_den = 8,
    .y_ratio_num = 1,
    .y_ratio_den = 1,
    .vertical_sector_deg = 120,
    .require_events = 2,
    .immediate_threshold = 200,
    .lock_ms = 175,
    .lock_events = 8,
    .idle_reset_ms = 175,
    .switch_threshold = 1,
    .mode = 0,
};

static const struct roba_axis_lock_config offset_cfg = {
    .x_ratio_num = 5,
    .x_ratio_den = 8,
    .y_ratio_num = 1,
    .y_ratio_den = 1,
    .vertical_sector_deg = 120,
    .angle_offset_deg = 30,
    .require_events = 2,
    .immediate_threshold = 200,
    .lock_ms = 175,
    .lock_events = 8,
    .idle_reset_ms = 175,
    .switch_threshold = 1,
    .mode = 0,
};

static enum roba_axis_direction choose_vector(
    const struct roba_axis_lock_config *config, int32_t x, int32_t y) {
    struct roba_axis_lock_state s = {.pending_x = x, .pending_y = y};
    return roba_axis_choose(&s, config);
}

static void initial_x_is_flushed(void) {
    struct roba_axis_lock_state s = {0};
    assert(roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_X, 3, 0).action == ROBA_AXIS_WAIT);
    struct roba_axis_lock_result r = roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_Y, 1, 1);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_X && r.value == 3);
}

static void initial_y_is_flushed(void) {
    struct roba_axis_lock_state s = {0};
    roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_X, 1, 0);
    struct roba_axis_lock_result r = roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_Y, -4, 1);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_Y && r.value == -4);
}

static void immediate_event_is_not_lost(void) {
    struct roba_axis_lock_state s = {0};
    struct roba_axis_lock_result r = roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_Y, 220, 0);
    assert(r.action == ROBA_AXIS_OUTPUT && r.value == 220);
}

static void cross_axis_switch_recovers_pending(void) {
    struct roba_axis_lock_config switch_cfg = cfg;
    struct roba_axis_lock_state s = {0};
    switch_cfg.idle_reset_ms = 0;
    roba_axis_lock_feed(&s, &switch_cfg, ROBA_AXIS_X, 4, 0);
    roba_axis_lock_feed(&s, &switch_cfg, ROBA_AXIS_Y, 1, 1);
    struct roba_axis_lock_result r = {0};
    for (int i = 0; i < 8; i++) {
        r = roba_axis_lock_feed(&s, &switch_cfg, ROBA_AXIS_Y, 1, 200 + i);
    }
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_Y && r.value == 8);
}

static void idle_resets_sampling(void) {
    struct roba_axis_lock_state s = {0};
    roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_X, 5, 0);
    roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_Y, 1, 1);
    assert(roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_Y, 2, 300).action == ROBA_AXIS_WAIT);
    struct roba_axis_lock_result r = roba_axis_lock_feed(&s, &cfg, ROBA_AXIS_X, 1, 301);
    assert(r.direction == ROBA_AXIS_Y && r.value == 2);
}

static void switch_threshold_retains_until_met(void) {
    struct roba_axis_lock_config c = cfg;
    struct roba_axis_lock_state s = {0};
    c.idle_reset_ms = 0;
    c.lock_ms = 0;
    c.lock_events = 0;
    c.switch_threshold = 3;
    roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 4, 0);
    roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 1, 1);
    assert(roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 2, 2).action == ROBA_AXIS_WAIT);
    struct roba_axis_lock_result r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 1, 3);
    assert(r.action == ROBA_AXIS_OUTPUT && r.value == 3);
}

static void free_mode_passes_input(void) {
    struct roba_axis_lock_config free_cfg = cfg;
    struct roba_axis_lock_state s = {0};
    free_cfg.mode = 1;
    struct roba_axis_lock_result r = roba_axis_lock_feed(&s, &free_cfg, ROBA_AXIS_X, -9, 0);
    assert(r.action == ROBA_AXIS_OUTPUT && r.value == -9);
}

static void angular_sectors_set_vertical_and_horizontal_widths(void) {
    assert(roba_sin_half_deg(60) == 5000);
    assert(roba_sin_half_deg(120) > 8640);
    assert((int64_t)60 * roba_sin_half_deg(120) >=
           (int64_t)100 * roba_sin_half_deg(60));
    assert(choose_vector(&angular_cfg, 100, 50) == ROBA_AXIS_X);
    assert(choose_vector(&angular_cfg, 100, 60) == ROBA_AXIS_Y);
    assert(choose_vector(&angular_cfg, -100, -50) == ROBA_AXIS_X);
    assert(choose_vector(&angular_cfg, -100, -60) == ROBA_AXIS_Y);
    assert(choose_vector(&angular_cfg, 0, 100) == ROBA_AXIS_Y);
}

static void positive_offset_rotates_vertical_center_left(void) {
    assert(choose_vector(&offset_cfg, -50, 87) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, 50, -87) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, 87, 50) == ROBA_AXIS_X);
    assert(choose_vector(&offset_cfg, -87, -50) == ROBA_AXIS_X);
}

static void angular_boundary_never_selects_an_empty_component(void) {
    assert(choose_vector(&offset_cfg, -100, 0) == ROBA_AXIS_X);
    assert(choose_vector(&offset_cfg, 0, 100) == ROBA_AXIS_Y);
    /* Near-boundary small vectors must not be flipped by truncation of the
     * rotated components. */
    assert(choose_vector(&offset_cfg, 4, 8) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, 8, 15) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, -4, -8) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, -8, -15) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, 8, 4) == ROBA_AXIS_X);
    assert(choose_vector(&offset_cfg, 15, 8) == ROBA_AXIS_X);
}

static void zero_axis_events_do_not_hold_or_clear_lock(void) {
    struct roba_axis_lock_config c = offset_cfg;
    c.idle_reset_ms = 0;
    struct roba_axis_lock_state s = {0};
    struct roba_axis_lock_result r =
        roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 0, 0);
    assert(r.action == ROBA_AXIS_WAIT);
    r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 10, 1);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_Y &&
           r.value == 10);

    /* Continuous X movement paired with the PMW3610's zero Y events.  The Y=0
     * event must not refresh the 175 ms guard or clear retained X input. */
    int switched = 0;
    int32_t switched_value = 0;
    int64_t switch_t = -1;
    int64_t lock_expiry_t = 1 + c.lock_ms;
    for (int i = 0; i < 26; i++) {
        int64_t t = 10 + (int64_t)i * 8;
        r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 6, t);
        if (r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_X) {
            if (!switched) {
                switched = 1;
                switched_value = r.value;
                switch_t = t;
            }
        }
        assert(!switched || t >= lock_expiry_t);
        r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 0, t);
        assert(r.action == ROBA_AXIS_OUTPUT);
        assert(r.direction == (switched ? ROBA_AXIS_X : ROBA_AXIS_Y));
        assert(r.value == 0);
    }
    assert(switched == 1);
    assert(switch_t >= lock_expiry_t);
    /* Every X=6 event before the switch (including the switch event) is
     * retained and flushed once. */
    int32_t expected_x_events = (int32_t)((switch_t - 10) / 8) + 1;
    assert(switched_value == expected_x_events * 6);
}

static void saturating_accumulators_do_not_overflow(void) {
    struct roba_axis_lock_state s = {0};
    roba_axis_accumulate(&s, ROBA_AXIS_X, INT32_MAX);
    roba_axis_accumulate(&s, ROBA_AXIS_X, INT32_MAX);
    assert(s.pending_x == INT32_MAX);
    assert(s.abs_x == INT32_MAX);
    roba_axis_accumulate(&s, ROBA_AXIS_X, INT32_MIN);
    assert(s.pending_x == -1);
    assert(s.abs_x == INT32_MAX);
    roba_axis_accumulate(&s, ROBA_AXIS_X, INT32_MIN);
    assert(s.pending_x == INT32_MIN);
    assert(s.abs_x == INT32_MAX);

    s.event_count = INT32_MAX;
    roba_axis_accumulate(&s, ROBA_AXIS_Y, INT16_MIN);
    assert(s.event_count == INT32_MAX);
    assert(s.pending_y == INT16_MIN);
    assert(s.abs_y == 32768);

    assert(roba_add_sat(INT32_MAX, 1) == INT32_MAX);
    assert(roba_add_sat(INT32_MIN, -1) == INT32_MIN);
    assert(roba_abs_sat(INT32_MIN) == INT32_MAX);
}

static void locked_y_opposite_x_roundtrip_stays_clean(void) {
    struct roba_axis_lock_config c = angular_cfg;
    c.idle_reset_ms = 0;
    c.lock_ms = 1000;
    c.lock_events = 0;
    struct roba_axis_lock_state s = {0};

    assert(roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 100, 0).action ==
           ROBA_AXIS_WAIT);
    struct roba_axis_lock_result r =
        roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 100, 1);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_Y);

    /* +X then -X while Y is locked cancels retained X displacement. */
    r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 10, 2);
    assert(r.action == ROBA_AXIS_WAIT && s.pending_x == 10 && s.abs_x == 10);
    r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, -10, 3);
    assert(r.action == ROBA_AXIS_WAIT && s.pending_x == 0 && s.abs_x == 20);

    /* Continuing on Y flushes Y and discards the cancelled X retention. */
    r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 5, 4);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_Y &&
           r.value == 5);
    assert(s.pending_x == 0 && s.abs_x == 0 && s.direction == ROBA_AXIS_Y);

    /* After the lock expires, a cross-axis event can switch with a
     * cancelled (zero) net retained delta and no phantom output. */
    struct roba_axis_lock_config short_lock = angular_cfg;
    short_lock.idle_reset_ms = 0;
    short_lock.lock_ms = 10;
    short_lock.lock_events = 0;
    struct roba_axis_lock_state t = {0};
    roba_axis_lock_feed(&t, &short_lock, ROBA_AXIS_Y, 100, 0);
    roba_axis_lock_feed(&t, &short_lock, ROBA_AXIS_Y, 100, 1);
    assert(roba_axis_lock_feed(&t, &short_lock, ROBA_AXIS_X, 10, 10).action ==
           ROBA_AXIS_WAIT);
    r = roba_axis_lock_feed(&t, &short_lock, ROBA_AXIS_X, -10, 12);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_X &&
           r.value == 0 && r.direction_changed);
    assert(t.pending_x == 0 && t.direction == ROBA_AXIS_X);
}

static void lock_expiry_works_from_uptime_zero(void) {
    struct roba_axis_lock_config c = angular_cfg;
    c.idle_reset_ms = 0;
    c.lock_ms = 175;
    c.lock_events = 0;
    struct roba_axis_lock_state s = {0};
    struct roba_axis_lock_result r =
        roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 300, 0);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_Y);
    assert(s.lock_expires_at_ms == 175);
    assert(roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 10, 174).action ==
           ROBA_AXIS_WAIT);
    r = roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 10, 175);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_X);
}

static void saturated_pending_switches_with_extreme_values(void) {
    struct roba_axis_lock_config c = angular_cfg;
    c.idle_reset_ms = 0;
    c.lock_ms = 2000000000;
    c.lock_events = 0;
    struct roba_axis_lock_state s = {0};
    roba_axis_lock_feed(&s, &c, ROBA_AXIS_Y, 300, 0);
    assert(s.direction == ROBA_AXIS_Y);
    for (int i = 0; i < 66000; i++) {
        struct roba_axis_lock_result r =
            roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, INT16_MAX, 1);
        assert(r.action == ROBA_AXIS_WAIT);
    }
    assert(s.pending_x == INT32_MAX);
    assert(s.abs_x == INT32_MAX);
    struct roba_axis_lock_result r =
        roba_axis_lock_feed(&s, &c, ROBA_AXIS_X, 1, 2000000001LL);
    assert(r.action == ROBA_AXIS_OUTPUT && r.direction == ROBA_AXIS_X);
    assert(r.value == INT32_MAX);
    assert(r.direction_changed);
    assert(s.pending_x == 0 && s.direction == ROBA_AXIS_X);
}

static void extreme_vectors_choose_a_valid_sector(void) {
    assert(choose_vector(&offset_cfg, INT32_MAX, INT32_MAX) == ROBA_AXIS_X ||
           choose_vector(&offset_cfg, INT32_MAX, INT32_MAX) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, INT32_MIN, INT32_MAX) == ROBA_AXIS_X ||
           choose_vector(&offset_cfg, INT32_MIN, INT32_MAX) == ROBA_AXIS_Y);
    assert(choose_vector(&angular_cfg, INT32_MAX, 0) == ROBA_AXIS_X);
    assert(choose_vector(&angular_cfg, 0, INT32_MAX) == ROBA_AXIS_Y);
    assert(choose_vector(&offset_cfg, INT32_MAX, 0) == ROBA_AXIS_X);
    assert(choose_vector(&offset_cfg, 0, INT32_MAX) == ROBA_AXIS_Y);
}

int main(void) {
    initial_x_is_flushed();
    initial_y_is_flushed();
    immediate_event_is_not_lost();
    cross_axis_switch_recovers_pending();
    idle_resets_sampling();
    switch_threshold_retains_until_met();
    free_mode_passes_input();
    angular_sectors_set_vertical_and_horizontal_widths();
    positive_offset_rotates_vertical_center_left();
    angular_boundary_never_selects_an_empty_component();
    zero_axis_events_do_not_hold_or_clear_lock();
    saturating_accumulators_do_not_overflow();
    locked_y_opposite_x_roundtrip_stays_clean();
    lock_expiry_works_from_uptime_zero();
    saturated_pending_switches_with_extreme_values();
    extreme_vectors_choose_a_valid_sector();
    puts("axis-lock tests passed");
    return 0;
}
