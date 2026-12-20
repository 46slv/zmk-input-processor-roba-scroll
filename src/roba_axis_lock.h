/* Axis-selection state for the unified scroll processor.
 * Zephyr-free so retention and lock rules can be host-tested.
 * SPDX-License-Identifier: MIT
 */
#ifndef ROBA_AXIS_LOCK_H
#define ROBA_AXIS_LOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <limits.h>

enum roba_axis_direction { ROBA_AXIS_NONE = 0, ROBA_AXIS_X = 1, ROBA_AXIS_Y = 2 };
enum roba_axis_action { ROBA_AXIS_WAIT = 0, ROBA_AXIS_OUTPUT = 1 };

struct roba_axis_lock_config {
    int32_t x_ratio_num, x_ratio_den;
    int32_t y_ratio_num, y_ratio_den;
    int32_t vertical_sector_deg;
    int32_t angle_offset_deg;
    int32_t require_events;
    int32_t immediate_threshold;
    int32_t lock_ms;
    int32_t lock_events;
    int32_t idle_reset_ms;
    int32_t switch_threshold;
    int32_t mode; /* 0 = snap, 1 = free */
};

struct roba_axis_lock_state {
    enum roba_axis_direction direction;
    int32_t pending_x, pending_y;
    int32_t abs_x, abs_y;
    int32_t event_count;
    int32_t lock_events_remaining;
    int64_t lock_expires_at_ms;
    int64_t last_event_ms;
    bool has_event;
};

struct roba_axis_lock_result {
    enum roba_axis_action action;
    enum roba_axis_direction direction;
    int32_t value;
    bool direction_changed;
};

static inline int32_t roba_abs_sat(int32_t value) {
    return value == INT32_MIN ? INT32_MAX : (value < 0 ? -value : value);
}

static inline int32_t roba_add_sat(int32_t a, int32_t b) {
    int64_t sum = (int64_t)a + b;
    return sum > INT32_MAX ? INT32_MAX : sum < INT32_MIN ? INT32_MIN : (int32_t)sum;
}

static inline int64_t roba_abs64(int64_t value) {
    return value < 0 ? -value : value;
}

/* Bhaskara I sine approximation in 0.5-degree units, scaled by 10000.
 * The maximum error is small enough for integer-degree snap boundaries and
 * avoids an FPU/libm dependency in the input hot path. */
static inline int32_t roba_sin_half_deg(int32_t angle_x2) {
    int32_t normalized = angle_x2 % 720;
    if (normalized < 0) normalized += 720;

    int32_t sign = 1;
    if (normalized > 360) {
        normalized = 720 - normalized;
        sign = -1;
    }

    int64_t product = (int64_t)normalized * (360 - normalized);
    int64_t denominator = 162000 - product;
    int32_t value = denominator == 0
        ? 0
        : (int32_t)((4 * product * 10000 + denominator / 2) / denominator);
    return sign * value;
}

static inline enum roba_axis_direction roba_axis_choose_sector(
    const struct roba_axis_lock_state *state,
    const struct roba_axis_lock_config *config) {
    /* Positive offset rotates the vertical center toward negative X (left).
     * Rotate the retained physical vector into that snap frame. */
    /* Keep rotated components scaled by 10000 until after the boundary
     * comparison. Dividing here truncated both components toward zero and
     * flipped the chosen axis for small vectors near a sector boundary
     * (e.g. physical (4,8) at 63.4 degrees selected X instead of Y). */
    int64_t horizontal = (int64_t)state->pending_x * 10000;
    int64_t vertical = (int64_t)state->pending_y * 10000;
    if (config->angle_offset_deg != 0) {
        int32_t offset_x2 = (config->angle_offset_deg % 360) * 2;
        int32_t sin_offset = roba_sin_half_deg(offset_x2);
        int32_t cos_offset = roba_sin_half_deg(180 - offset_x2);
        horizontal =
            (int64_t)state->pending_x * cos_offset +
            (int64_t)state->pending_y * sin_offset;
        vertical =
            -(int64_t)state->pending_x * sin_offset +
            (int64_t)state->pending_y * cos_offset;
    }

    /* Each vertical direction receives vertical_sector_deg. The remaining
     * angle is split equally between the two horizontal directions. The
     * horizontal half-width in 0.5-degree units is 180 - vertical width. */
    int32_t boundary_x2 = 180 - config->vertical_sector_deg;
    int32_t sin_boundary = roba_sin_half_deg(boundary_x2);
    int32_t cos_boundary = roba_sin_half_deg(180 - boundary_x2);
    bool choose_y = roba_abs64(vertical) * cos_boundary >=
                    roba_abs64(horizontal) * sin_boundary;

    /* Never select an empty output component on an exact sector boundary. */
    if (choose_y && state->pending_y == 0 && state->pending_x != 0) {
        return ROBA_AXIS_X;
    }
    if (!choose_y && state->pending_x == 0 && state->pending_y != 0) {
        return ROBA_AXIS_Y;
    }
    return choose_y ? ROBA_AXIS_Y : ROBA_AXIS_X;
}

static inline void roba_axis_lock_reset(struct roba_axis_lock_state *state) {
    state->direction = ROBA_AXIS_NONE;
    state->pending_x = state->pending_y = 0;
    state->abs_x = state->abs_y = 0;
    state->event_count = 0;
    state->lock_events_remaining = 0;
    state->lock_expires_at_ms = 0;
    state->last_event_ms = 0;
    state->has_event = false;
}

static inline bool roba_axis_lock_active(const struct roba_axis_lock_state *state,
                                         const struct roba_axis_lock_config *config,
                                         int64_t now_ms) {
    bool time_active = config->lock_ms > 0 && now_ms < state->lock_expires_at_ms;
    return time_active || state->lock_events_remaining > 0;
}

static inline enum roba_axis_direction roba_axis_choose(
    const struct roba_axis_lock_state *state,
    const struct roba_axis_lock_config *config) {
    if (config->vertical_sector_deg > 0 &&
        config->vertical_sector_deg < 180) {
        return roba_axis_choose_sector(state, config);
    }

    int64_t ax = state->abs_x, ay = state->abs_y;
    if (ay * config->y_ratio_den > ax * config->y_ratio_num) return ROBA_AXIS_Y;
    if (ay * config->x_ratio_den < ax * config->x_ratio_num) return ROBA_AXIS_X;
    /* Flush the retained gesture even in the old module's undecided band. */
    return ay >= ax ? ROBA_AXIS_Y : ROBA_AXIS_X;
}

static inline void roba_axis_start_lock(struct roba_axis_lock_state *state,
                                        const struct roba_axis_lock_config *config,
                                        enum roba_axis_direction direction,
                                        int64_t now_ms) {
    state->direction = direction;
    state->lock_events_remaining = config->lock_events;
    if (config->lock_ms > 0) {
        state->lock_expires_at_ms =
            now_ms > INT64_MAX - (int64_t)config->lock_ms
                ? INT64_MAX
                : now_ms + config->lock_ms;
    } else {
        state->lock_expires_at_ms = 0;
    }
}

static inline void roba_axis_accumulate(struct roba_axis_lock_state *state,
                                        enum roba_axis_direction axis,
                                        int32_t value) {
    if (axis == ROBA_AXIS_X) {
        state->pending_x = roba_add_sat(state->pending_x, value);
        state->abs_x = roba_add_sat(state->abs_x, roba_abs_sat(value));
    } else {
        state->pending_y = roba_add_sat(state->pending_y, value);
        state->abs_y = roba_add_sat(state->abs_y, roba_abs_sat(value));
    }
    if (state->event_count < INT32_MAX) state->event_count++;
}

static inline void roba_axis_clear_pending(struct roba_axis_lock_state *state) {
    state->pending_x = state->pending_y = 0;
    state->abs_x = state->abs_y = 0;
    state->event_count = 0;
}

static inline struct roba_axis_lock_result roba_axis_lock_feed(
    struct roba_axis_lock_state *state,
    const struct roba_axis_lock_config *config,
    enum roba_axis_direction event_axis,
    int32_t value,
    int64_t now_ms) {
    struct roba_axis_lock_result result = {ROBA_AXIS_WAIT, state->direction, 0, false};

    if (config->mode == 1) {
        result.action = ROBA_AXIS_OUTPUT;
        result.direction = event_axis;
        result.value = value;
        result.direction_changed = state->direction != event_axis;
        state->direction = event_axis;
        state->last_event_ms = now_ms;
        state->has_event = true;
        return result;
    }

    if (state->has_event && config->idle_reset_ms > 0 &&
        now_ms - state->last_event_ms >= config->idle_reset_ms) {
        roba_axis_lock_reset(state);
    }
    state->last_event_ms = now_ms;
    state->has_event = true;

    if (state->direction != ROBA_AXIS_NONE) {
        if (value == 0) {
            /* PMW3610 reports both X and Y on every motion burst, including
             * a zero-valued non-moving axis.  A zero event is not motion on
             * the locked axis: it must not clear retained cross-axis input,
             * consume the event guard, or extend the time guard.  Otherwise
             * continuous motion on the other axis keeps producing zero events
             * on the locked axis and the lock can never expire.  Emit a zero
             * keep-alive on the locked axis so listener sync/timing state is
             * preserved. */
            result.action = ROBA_AXIS_OUTPUT;
            result.direction = state->direction;
            result.value = 0;
            return result;
        }
        if (state->lock_events_remaining > 0) state->lock_events_remaining--;
        if (event_axis == state->direction) {
            roba_axis_clear_pending(state);
            if (config->lock_ms > 0) state->lock_expires_at_ms = now_ms + config->lock_ms;
            result.action = ROBA_AXIS_OUTPUT;
            result.direction = state->direction;
            result.value = value;
            return result;
        }

        roba_axis_accumulate(state, event_axis, value);
        if (roba_axis_lock_active(state, config, now_ms)) return result;
        int32_t cross_abs = event_axis == ROBA_AXIS_X ? state->abs_x : state->abs_y;
        if (cross_abs < config->switch_threshold) return result;

        enum roba_axis_direction old = state->direction;
        int32_t output = event_axis == ROBA_AXIS_X ? state->pending_x : state->pending_y;
        roba_axis_clear_pending(state);
        roba_axis_start_lock(state, config, event_axis, now_ms);
        result.action = ROBA_AXIS_OUTPUT;
        result.direction = event_axis;
        result.value = output;
        result.direction_changed = old != event_axis;
        return result;
    }

    roba_axis_accumulate(state, event_axis, value);
    int32_t required = config->require_events > 0 ? config->require_events : 1;
    bool enough = state->event_count >= required;
    bool immediate = state->abs_x >= config->immediate_threshold ||
                     state->abs_y >= config->immediate_threshold;
    if (!enough && !immediate) return result;

    enum roba_axis_direction selected = roba_axis_choose(state, config);
    int32_t output = selected == ROBA_AXIS_X ? state->pending_x : state->pending_y;
    roba_axis_clear_pending(state);
    roba_axis_start_lock(state, config, selected, now_ms);
    result.action = ROBA_AXIS_OUTPUT;
    result.direction = selected;
    result.value = output;
    result.direction_changed = true;
    return result;
}

#endif
