/*
 * Runtime configuration API for the roba_scroll input processor.
 *
 * Allows scroll, inertia, friction and axis-snap settings to be changed
 * without rebuilding firmware, and explicitly persisted to Zephyr
 * settings (NVS).  SET updates RAM only; SAVE is the only operation
 * that writes flash.  MIT licensed, self-contained implementation.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ZMK_ROBA_SCROLL_RUNTIME_H
#define ZMK_ROBA_SCROLL_RUNTIME_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ENOTSUP
#ifdef EOPNOTSUPP
#define ENOTSUP EOPNOTSUPP
#else
#define ENOTSUP 95
#endif
#endif

#define ROBA_SCROLL_RUNTIME_ABI_VERSION 1

/* Persisted blob: [version u8][field_count u8][reserved u16 LE=0]
 * followed by ROBA_SCROLL_FIELD_COUNT little-endian int32 values in
 * ascending field-id order (id 1 first).  Fixed size, no struct
 * padding dependence. */
#define ROBA_SCROLL_SETTINGS_VERSION 1
#define ROBA_SCROLL_SETTINGS_BLOB_SIZE (4 + 4 * ROBA_SCROLL_FIELD_COUNT)

/* Field identifiers are explicit and stable across releases.  Id 0 is
 * invalid.  Fields not listed here (axis/layer/swap-mod/unlock-mod/
 * exact-magnitude/invert/limit/span/tick/gesture-timeout/suppress/
 * handoff and the fixed axis-lock geometry) remain compile-time DT
 * configuration. */
enum roba_scroll_field_id {
    ROBA_SCROLL_FIELD_INVALID = 0,

    /* Speed and active scaling */
    ROBA_SCROLL_FIELD_SCALE = 1,                    /* 1..1000 */
    ROBA_SCROLL_FIELD_SCALE_DIV = 2,                /* 1..1000 */
    ROBA_SCROLL_FIELD_ACTIVE_LOW_SPEED_THRESHOLD = 3, /* 0..500 */
    ROBA_SCROLL_FIELD_ACTIVE_LOW_SPEED_BOOST = 4,   /* 0..1000 */
    ROBA_SCROLL_FIELD_ACTIVE_LOW_SPEED_EAGER = 5,   /* 0..1000 */

    /* Inertia, decay and friction */
    ROBA_SCROLL_FIELD_GAIN = 6,                     /* 0..1000 */
    ROBA_SCROLL_FIELD_BLEND = 7,                    /* 0..1000 */
    ROBA_SCROLL_FIELD_START = 8,                    /* 1..500 */
    ROBA_SCROLL_FIELD_MOVE = 9,                     /* 0..1000 */
    ROBA_SCROLL_FIELD_MIN_EVENTS = 10,              /* 1..20 */
    ROBA_SCROLL_FIELD_DECEL_SAMPLES = 11,           /* 0..20 */
    ROBA_SCROLL_FIELD_DECEL_RATIO = 12,             /* 100..999 */
    ROBA_SCROLL_FIELD_RELEASE_MS = 13,              /* 4..500 */
    ROBA_SCROLL_FIELD_FAST = 14,                    /* 0..500 */
    ROBA_SCROLL_FIELD_SLOW = 15,                    /* 0..500 */
    ROBA_SCROLL_FIELD_DECAY_FAST = 16,              /* 1..999 */
    ROBA_SCROLL_FIELD_DECAY_SLOW = 17,              /* 1..999 */
    ROBA_SCROLL_FIELD_DECAY_TAIL = 18,              /* 1..999 */
    ROBA_SCROLL_FIELD_FRICTION = 19,                /* 0..5000 */
    ROBA_SCROLL_FIELD_STOP = 20,                    /* 0..200 */
    ROBA_SCROLL_FIELD_PEAK_DECAY = 21,              /* 1..1000 */

    /* Axis snap and lock */
    ROBA_SCROLL_FIELD_AXIS_MODE = 22,               /* 0..1 */
    ROBA_SCROLL_FIELD_SNAP_VERTICAL_SECTOR_DEG = 23, /* 1..179 */
    ROBA_SCROLL_FIELD_SNAP_ANGLE_OFFSET_DEG = 24,   /* -180..180 */
    ROBA_SCROLL_FIELD_SNAP_LOCK_MS = 25,            /* 0..2000 */
    ROBA_SCROLL_FIELD_SNAP_IDLE_MS = 26,            /* 0..2000 */
};

/* Number of valid runtime fields (ids 1..ROBA_SCROLL_FIELD_COUNT). */
#define ROBA_SCROLL_FIELD_COUNT 26

struct roba_scroll_field_kv {
    uint8_t id;
    int32_t value;
};

struct roba_scroll_field_info {
    uint8_t id;
    int32_t min_val;
    int32_t max_val;
    int32_t current;     /* value active in RAM now */
    int32_t default_val; /* compile-time DT default */
    int32_t saved_val;   /* persisted baseline (DT default if none) */
};

struct roba_scroll_runtime_status {
    uint8_t abi_version;
    uint8_t field_count;
    bool has_saved;
    bool dirty;               /* current differs from saved baseline */
    bool settings_supported;  /* CONFIG_SETTINGS enabled */
};

/*
 * Return 0 on success, or a negative errno value.
 * - -EINVAL: null pointer or invalid field id/range.
 * - -ENODEV: no roba_scroll processor instance initialised.
 * - -ENOTSUP: capability unavailable (e.g. save without CONFIG_SETTINGS).
 */
int roba_scroll_runtime_get_status(struct roba_scroll_runtime_status *out);
int roba_scroll_runtime_get_field(uint8_t field_id,
                                  struct roba_scroll_field_info *out);

/* Validate every pair first, then apply atomically to RAM.  Any invalid
 * id or out-of-range value rejects the whole batch with -EINVAL and
 * changes nothing.  Never writes flash. */
int roba_scroll_runtime_set_fields(const struct roba_scroll_field_kv *pairs,
                                   size_t count);

/* Explicit SAVE.  Writes "roba/scroll" to settings only when the current
 * RAM configuration differs from the DT default; otherwise deletes the
 * stored key so the device keeps following DT defaults. */
int roba_scroll_runtime_save(void);

/* Restore saved values if present, otherwise DT defaults.  RAM only. */
int roba_scroll_runtime_revert(void);

/* Delete the stored key and restore DT defaults.  With CONFIG_SETTINGS
 * disabled the RAM reset is still applied and -ENOTSUP is returned. */
int roba_scroll_runtime_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* ZMK_ROBA_SCROLL_RUNTIME_H */
