/*
 * Pure math helpers for the scroll-inertia input processor.
 *
 * Split out from the main driver so the numeric invariants (EMA,
 * peak update, decay, fixed-point accumulate) can be unit-tested on
 * the host without pulling in Zephyr or ZMK.  The state machine and
 * anything that touches Zephyr APIs lives in the driver .c file.
 *
 * Derived from mjmjm0101/zmk-input-processor-scroll-inertia at f7dadef.
 * SPDX-License-Identifier: MIT
 */

#ifndef ZMK_INPUT_PROCESSOR_ROBA_SCROLL_MATH_H
#define ZMK_INPUT_PROCESSOR_ROBA_SCROLL_MATH_H

#include <stdbool.h>
#include <stdint.h>

#include "roba_axis_lock.h"

/* Fixed-point: 8-bit fractional part (×256) */
#define FP_SHIFT 8
#define FP_SCALE (1 << FP_SHIFT)

/* Configuration (read from Devicetree at compile time in the driver,
 * populated directly in host tests).  POD-only so it can be brace-
 * initialised and compared in tests.
 *
 * Advanced-tuning constants (decel-samples, gesture-timeout,
 * decel-ratio, suppress-limit, peak-decay, min-events) are exposed
 * as Devicetree properties; see dts/bindings/...yaml for defaults
 * and recommended ranges. */
struct scroll_inertia_config {
    int32_t gain;
    int32_t blend;

    int32_t start_fp;
    int32_t move;
    int32_t release_ms;

    int32_t fast_fp;
    int32_t decay_fast;
    int32_t decay_slow;
    int32_t slow_fp;
    int32_t decay_tail;
    int32_t friction_fp;
    int32_t stop_fp;

    /* Raw (user-facing) values from which the fixed-point fields above
     * are recomputed by roba_scroll_recompute_derived(). */
    int32_t start;
    int32_t fast;
    int32_t slow;
    int32_t friction;
    int32_t stop;

    int32_t scale;
    int32_t scale_div;
    int32_t active_low_speed_threshold;
    int32_t active_low_speed_boost;
    int32_t active_low_speed_eager;
    int32_t limit_fp;
    int32_t span_ms;
    int32_t tick_ms;

    int32_t axis;
    int32_t layer;
    int32_t swap_mod;
    int32_t unlock_mod;

    int32_t min_events;
    int32_t decel_samples;
    int32_t decel_ratio;
    int32_t peak_decay;
    int32_t gesture_timeout_ms;
    int32_t suppress_limit;
    int32_t handoff_ms;

    /* When non-zero, all magnitude computations use the exact
     * Pythagorean formula sqrt(a² + b²) instead of the fast_magnitude
     * approximation (max + min/2, up to ~12% over the true magnitude
     * at atan(1/2) and +6% at 45°).  The exact path makes thresholds
     * (start, stop, decel_ratio, suppress) and the cross-axis merge
     * strictly angle-invariant; the approximation keeps the original
     * integer-only hot path.  Opt-in via the DT `exact-magnitude`
     * boolean; default is the approximation. */
    int32_t exact_magnitude;

    int32_t invert_x;
    int32_t invert_y;

    struct roba_axis_lock_config axis_lock;
};

static inline int32_t abs32(int32_t v) {
    return v < 0 ? (v == INT32_MIN ? INT32_MAX : -v) : v;
}

/* Saturating int64 arithmetic helpers for arithmetic paths that can
 * receive saturated retained sums or pathological devicetree values. */
static inline int64_t roba_add_sat64(int64_t a, int64_t b) {
    if (b > 0 && a > INT64_MAX - b) return INT64_MAX;
    if (b < 0 && a < INT64_MIN - b) return INT64_MIN;
    return a + b;
}

static inline int64_t roba_mul_sat64(int64_t a, int64_t b) {
    if (a == 0 || b == 0) return 0;
    if (a > 0) {
        if (b > 0) {
            if (a > INT64_MAX / b) return INT64_MAX;
        } else {
            if (b < INT64_MIN / a) return INT64_MIN;
        }
    } else {
        if (b > 0) {
            if (a < INT64_MIN / b) return INT64_MIN;
        } else {
            if (a < INT64_MAX / b) return INT64_MAX;
        }
    }
    return a * b;
}

/* Integer approximation of sqrt(a² + b²).
 * Uses max(|a|,|b|) + min(|a|,|b|)/2  (max error ~12% at atan(1/2),
 * +6% at 45°; always overestimates, so a diagonal is never *smaller*
 * than the true magnitude).  Inputs are widened to int64 and the
 * result saturates at INT32_MAX so extreme retained values cannot
 * overflow. */
static inline int32_t fast_magnitude(int32_t a, int32_t b) {
    int64_t aa = a < 0 ? -(int64_t)a : (int64_t)a;
    int64_t bb = b < 0 ? -(int64_t)b : (int64_t)b;
    int64_t hi = aa > bb ? aa : bb;
    int64_t lo = aa > bb ? bb : aa;
    int64_t mag = hi + (lo >> 1);
    return mag > INT32_MAX ? INT32_MAX : (int32_t)mag;
}

/* Integer square root of a non-negative 64-bit value, rounded down.
 * Newton's iteration converges in ≤ 6 steps for inputs up to the
 * int64 range.  Kept integer-only to preserve the codebase's no-libm
 * policy; FPU-enabled ZMK targets would be marginally faster with
 * sqrtf, but the savings don't justify the libm dependency.
 * The return type is int64 because sqrt(INT64_MAX) exceeds INT32_MAX;
 * exact_magnitude() saturates back to int32 for its callers. */
static inline int64_t isqrt64(int64_t n) {
    if (n <= 0) return 0;
    int64_t x = n;
    int64_t y = (x >> 1) + (x & 1);
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

/* Exact integer magnitude: floor(sqrt(a² + b²)).
 * int64 intermediate so inputs near limit_fp don't overflow
 * (limit_fp can reach ~limit * 256, whose square exceeds int32). */
static inline int32_t exact_magnitude(int32_t a, int32_t b) {
    int64_t aa = (int64_t)a * a;
    int64_t bb = (int64_t)b * b;
    int64_t root = isqrt64(aa + bb);
    return root > INT32_MAX ? INT32_MAX : (int32_t)root;
}

/* Magnitude dispatcher.  All internal call sites that used to invoke
 * fast_magnitude directly now route through this so a single DT
 * property (`exact-magnitude`) flips every threshold comparison and
 * the cross-axis merge at once.  The default path (cfg->exact_magnitude
 * == 0) compiles to a predictable branch plus the original fast
 * inline, so host tests calling fast_magnitude directly still measure
 * the same numeric invariants. */
static inline int32_t magnitude(int32_t a, int32_t b,
                                const struct scroll_inertia_config *cfg) {
    if (cfg->exact_magnitude) return exact_magnitude(a, b);
    return fast_magnitude(a, b);
}

static inline int32_t clamp_velocity(int32_t vel, int32_t limit_fp) {
    if (vel > limit_fp)  return limit_fp;
    if (vel < -limit_fp) return -limit_fp;
    return vel;
}

/* Defensive guards against pathological DT values.  We don't try to
 * "auto-correct" every odd setting (that would silently mask user
 * mistakes); we only protect against the two values that would crash
 * or busy-loop: a zero divisor and a zero tick interval. */
static inline int32_t safe_scale_div(int32_t v) { return v > 0 ? v : 1; }
static inline int32_t safe_tick_ms(int32_t v)   { return v > 0 ? v : 1; }

/* Match ZMK's HID Resolution Multiplier normalization for direct-HID coast
 * reports.  The feature report carries logical L (0..15), physical multiplier
 * P = L + 1; the host scales wheel deltas by P, so emit (value * P) / 16 with
 * a carried remainder (1/16 output units).  This is the same arithmetic used
 * in the patched input_listener apply_resolution_scaling(): P = 16 is the
 * identity, P = 1 divides by 16, and all multipliers preserve total distance
 * in the host's normalized units. */
static inline int16_t roba_resolution_scale(int16_t value, int16_t *remainder,
                                            uint8_t logical_multiplier) {
    int32_t p = (int32_t)(logical_multiplier & 0x0F) + 1;
    int32_t acc = (int32_t)value * p + (int32_t)*remainder;
    int32_t scaled = acc / 16;
    *remainder = (int16_t)(acc - scaled * 16);
    if (scaled > INT16_MAX) return INT16_MAX;
    if (scaled < INT16_MIN) return INT16_MIN;
    return (int16_t)scaled;
}

/* Scale an active integer event while retaining the fractional numerator.
 * This is the active-path counterpart of accumulate_and_emit used by coast. */
static inline int32_t scale_active_with_remainder(
    int32_t value, int64_t *remainder, int32_t *direction,
    const struct scroll_inertia_config *cfg) {
    int32_t divisor = safe_scale_div(cfg->scale_div);
    int64_t product = (int64_t)value * cfg->scale;
    int32_t input_direction = value > 0 ? 1 : value < 0 ? -1 : 0;

    /* Fractional movement from the previous direction must not delay a
     * deliberate reversal. Keep borrowed eager output for same-direction
     * motion, but discard it when the physical input direction changes. */
    if (input_direction != 0) {
        if (*direction != 0 && input_direction != *direction) {
            *remainder = 0;
        }
        *direction = input_direction;
    }

    int64_t accumulator_divisor = divisor;

    /* Boost only small active deltas. The extra scale tapers linearly to
     * zero at the threshold, so medium/high input and coast stay unchanged.
     * A disabled boost preserves the original arithmetic exactly. */
    int32_t threshold = cfg->active_low_speed_threshold;
    int32_t boost = cfg->active_low_speed_boost;
    int32_t magnitude = abs32(value);
    if (threshold > 0 && boost > 0) {
        if (boost > 1000) boost = 1000;
        int32_t extra_permille = magnitude < threshold
            ? (int64_t)boost * (threshold - magnitude) / threshold
            : 0;
        int32_t factor_permille = 1000 + extra_permille;
        if (product > 0 && product > INT64_MAX / factor_permille) {
            product = INT64_MAX;
        } else if (product < 0 && product < INT64_MIN / factor_permille) {
            product = INT64_MIN;
        } else {
            product *= factor_permille;
        }

        accumulator_divisor = (int64_t)divisor * 1000;
    }
    if (product > 0 && *remainder > INT64_MAX - product) {
        *remainder = INT64_MAX;
    } else if (product < 0 && *remainder < INT64_MIN - product) {
        *remainder = INT64_MIN;
    } else {
        *remainder += product;
    }
    int64_t divided_remainder = *remainder;
    int32_t eager = cfg->active_low_speed_eager;
    if (input_direction != 0 && magnitude < threshold && eager > 0) {
        /* Advance the quantization phase without increasing long-term
         * distance. Any early whole unit is borrowed from the retained
         * remainder and repaid by later same-direction input. */
        if (eager > 500) eager = 500;
        int64_t advance = accumulator_divisor * (int64_t)eager / 1000;
        divided_remainder = roba_add_sat64(
            divided_remainder, input_direction > 0 ? advance : -advance);
    }

    int64_t output = divided_remainder / accumulator_divisor;
    *remainder -= output * accumulator_divisor;
    if (output > INT32_MAX) return INT32_MAX;
    if (output < INT32_MIN) return INT32_MIN;
    return (int32_t)output;
}

/* ------------------------------------------------------------------ */
/* Per-axis math operations                                            */
/* ------------------------------------------------------------------
 * Shared math used by the Y and X paths in TRACKING, cross-axis, and
 * COASTING.  All fixed-point conversions use `* FP_SCALE` rather than
 * `<< FP_SHIFT` so negative deltas don't invoke undefined behaviour on
 * strict toolchains.
 * ------------------------------------------------------------------ */

/* EMA velocity update: vel = (delta * gain + vel * blend) / 1000, clamped.
 * The accumulation is done and clamped in int64 so saturated or
 * extreme raw deltas cannot narrow before the limit check. */
static inline int32_t update_velocity_ema(int32_t raw_value, int32_t vel,
                                          const struct scroll_inertia_config *cfg) {
    int64_t delta_fp = (int64_t)raw_value * FP_SCALE;
    int64_t sum = roba_add_sat64(
        roba_mul_sat64(delta_fp, cfg->gain),
        roba_mul_sat64((int64_t)vel, cfg->blend));
    int64_t updated = sum / 1000;
    if (updated > cfg->limit_fp) return cfg->limit_fp;
    if (updated < -(int64_t)cfg->limit_fp) return -cfg->limit_fp;
    return (int32_t)updated;
}

/* Did the velocity flip direction relative to the peak?  Guarded
 * against zero on either side so a truncation-to-zero isn't misread as
 * a reversal. */
static inline bool peak_reversed(int32_t vel, int32_t peak) {
    return peak != 0 && vel != 0 && (vel > 0) != (peak > 0);
}

/* Peak update: on direction reversal, snap to the new velocity.  Same
 * direction, hold the peak while the EMA is below it, but let the
 * peak drift toward the EMA so a transient spike doesn't leave an
 * inflated peak forever. */
static inline int32_t update_peak(int32_t vel, int32_t peak,
                                  const struct scroll_inertia_config *cfg) {
    if (peak_reversed(vel, peak)) return vel;
    if (abs32(vel) > abs32(peak)) return vel;
    int32_t decayed = (int64_t)peak * cfg->peak_decay / 1000;
    return abs32(decayed) > abs32(vel) ? decayed : vel;
}

/* Three-stage multiplicative decay rate: select decay_fast /
 * decay_slow / decay_tail based on the fast_fp and slow_fp boundaries.
 * The `speed` argument is `|vel|` in the 1D case and vector magnitude
 * in the 2D case — both are "speed in fixed-point" as far as the zone
 * thresholds are concerned. */
static inline int32_t select_decay_rate(int32_t speed,
                                        const struct scroll_inertia_config *cfg) {
    return speed > cfg->fast_fp ? cfg->decay_fast
         : speed > cfg->slow_fp ? cfg->decay_slow
         :                        cfg->decay_tail;
}

/* Scale the per-tick decay rate by the commit-based taper.  Shared by
 * apply_decay (1D) and apply_decay_2d (2D) — both feed in the current
 * speed (|vel| or magnitude) and the initial speed captured at
 * to_coasting, and the formula is identical:
 *
 *     taper_lin = max(0, speed - stop_fp) / max(init_speed - stop_fp, 1)
 *     taper     = taper_lin²   (weights the effect toward the top)
 *     full_extra = base_loss × (1000 - commit_permille) / commit_permille
 *     scaled_loss = base_loss + full_extra × taper
 *
 * The squared taper concentrates the commit-based acceleration in the
 * upper speed band: at the top of the coast (speed ≈ init_speed) taper
 * ≈ 1 and weakly-committed flicks burn through the initial phase
 * quickly; in the mid speed band the effect drops off steeply so the
 * coast retains the velocity it needs for smooth accumulate_and_emit
 * output; as speed approaches stop_fp, taper → 0 and the loss returns
 * to the baseline rate.  Stopping behaviour stays identical
 * regardless of commitment — only the upper band shrinks.
 *
 * Pass commit_permille = 1000 (or init_speed = 0) to short-circuit to
 * the unscaled baseline decay (used by host tests). */
static inline int32_t apply_commit_taper(int32_t d, int32_t speed,
                                         int32_t init_speed,
                                         int32_t commit_permille,
                                         const struct scroll_inertia_config *cfg) {
    if (!(commit_permille > 0 && commit_permille < 1000 &&
          init_speed > cfg->stop_fp)) {
        return d;
    }
    int32_t vel_above = speed > cfg->stop_fp ? speed - cfg->stop_fp : 0;
    int32_t init_above = init_speed - cfg->stop_fp;
    int32_t taper = (int64_t)vel_above * 1000 / init_above;
    if (taper > 1000) taper = 1000;
    taper = (int64_t)taper * taper / 1000;
    int32_t base_loss = 1000 - d;
    int32_t full_extra = (int64_t)base_loss * (1000 - commit_permille)
                         / commit_permille;
    int32_t extra = (int64_t)full_extra * taper / 1000;
    int32_t scaled_loss = base_loss + extra;
    if (scaled_loss > 1000) scaled_loss = 1000;
    return 1000 - scaled_loss;
}

/* One tick of velocity decay: three-stage multiplicative rate
 * (select_decay_rate) optionally scaled by the commit taper
 * (apply_commit_taper), then additive Coulomb friction. */
static inline void apply_decay(int32_t *vel,
                               const struct scroll_inertia_config *cfg,
                               int32_t commit_permille,
                               int32_t init_vel) {
    int32_t av = abs32(*vel);
    int32_t d = select_decay_rate(av, cfg);
    d = apply_commit_taper(d, av, init_vel, commit_permille, cfg);
    *vel = (int64_t)(*vel) * d / 1000;
    if (cfg->friction_fp > 0) {
        if (*vel > cfg->friction_fp)       *vel -= cfg->friction_fp;
        else if (*vel < -cfg->friction_fp) *vel += cfg->friction_fp;
        else                                *vel = 0;
    }
}

/* 2D magnitude-based decay for AXIS_BOTH coasting.  Same decay and
 * friction model as apply_decay, but driven by the vector magnitude of
 * (vel_y, vel_x) so diagonal coasts behave the same as axis-aligned
 * ones of the same physical speed.
 *
 * The per-axis apply_decay path is already correct for single-axis
 * mode (vel == magnitude in 1D) and stays in use there; this function
 * is only called from the AXIS_BOTH branch of the tick handler.
 *
 * Differences from the per-axis model a user would observe on a
 * diagonal:
 *   - Friction is a single Coulomb subtraction on the magnitude, so
 *     the effective deceleration along the direction of motion is
 *     friction_fp (not √2 × friction_fp as it is in per-axis).
 *   - Zone boundaries (fast_fp, slow_fp) are crossed based on the
 *     vector magnitude, so a 45° flick transitions zones at the same
 *     physical speed as an axis-aligned one.
 *
 * Multiplicative decay was already symmetric (scaling both axes by
 * the same factor scales the magnitude by that factor) so no
 * perceptual change there. */
static inline void apply_decay_2d(int32_t *vel_y, int32_t *vel_x,
                                  const struct scroll_inertia_config *cfg,
                                  int32_t commit_permille,
                                  int32_t init_mag) {
    int32_t mag = magnitude(*vel_y, *vel_x, cfg);
    if (mag == 0) return;

    int32_t d = select_decay_rate(mag, cfg);
    d = apply_commit_taper(d, mag, init_mag, commit_permille, cfg);

    int32_t new_mag = (int64_t)mag * d / 1000;
    if (cfg->friction_fp > 0) {
        new_mag = new_mag > cfg->friction_fp ? new_mag - cfg->friction_fp : 0;
    }

    if (new_mag == 0) {
        *vel_y = 0;
        *vel_x = 0;
        return;
    }
    *vel_y = (int64_t)(*vel_y) * new_mag / mag;
    *vel_x = (int64_t)(*vel_x) * new_mag / mag;
}

/* Accumulate sub-unit velocity into *accum and emit the whole-unit
 * delta, keeping the fractional remainder in *accum so slow tails
 * still tick out discrete scroll events.
 *
 * Whole units truncate toward zero in both directions (C division
 * semantics) instead of using an implementation-defined arithmetic
 * right shift.  The remainder therefore keeps the sign of the
 * accumulated delta and positive/negative motion of equal magnitude
 * emits the same number of whole units. */
static inline int16_t accumulate_and_emit(int32_t vel, int32_t *accum,
                                          const struct scroll_inertia_config *cfg,
                                          int32_t sdiv) {
    int64_t delta = (int64_t)vel * cfg->scale / sdiv;
    int64_t acc = (int64_t)*accum + delta;
    if (acc > INT32_MAX) acc = INT32_MAX;
    else if (acc < INT32_MIN) acc = INT32_MIN;
    int64_t emit = acc / FP_SCALE;
    *accum = (int32_t)(acc - emit * FP_SCALE);
    if (emit > INT16_MAX) return INT16_MAX;
    if (emit < INT16_MIN) return INT16_MIN;
    return (int16_t)emit;
}

#endif /* ZMK_INPUT_PROCESSOR_ROBA_SCROLL_MATH_H */
