/*
 * Host-side tests for the roba_scroll runtime configuration API,
 * validation, atomic apply, state reset, processor integration, and
 * NVS settings persistence.
 *
 * Compiled as a matrix of CONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0/1 and
 * CONFIG_SETTINGS=0/1 (see tests/Makefile).  SPDX-License-Identifier: MIT
 */

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "roba_test_dt.h"
#include "zmk/pointing/resolution_multipliers.h"

#include "../src/input_processor_roba_scroll.c"

/* ------------------------------------------------------------------ */
/* Deterministic host platform                                         */
/* ------------------------------------------------------------------ */

#define TEST_MAX_WORKS 4
#define TEST_MAX_REPORTS 1024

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

/* Settings storage mock. */
#if IS_ENABLED(CONFIG_SETTINGS)
static int mock_present;
static uint8_t mock_blob[ROBA_SCROLL_SETTINGS_BLOB_SIZE];
static size_t mock_blob_len;
static int mock_save_calls;
static int mock_delete_calls;
static int mock_save_rc;
static int mock_delete_rc;
static char mock_last_name[32];
static void (*mock_save_hook)(void);
static void (*mock_delete_hook)(void);

struct mock_io_obs {
    int lock_held;
    int get_status_rc;
    bool has_saved;
    bool dirty;
    int get_field_rc;
    int32_t field_current;
    int32_t field_saved;
    int set_fields_rc;
    int mid_edit_rc;
    int mid_status_rc;
    bool mid_dirty;
};

static struct mock_io_obs mock_io;

static void mock_io_observe_enter(void) {
    mock_io.lock_held = scroll_inertia_data_0.runtime_lock.locked;
    struct roba_scroll_runtime_status st = {0};
    mock_io.get_status_rc = roba_scroll_runtime_get_status(&st);
    mock_io.has_saved = st.has_saved;
    mock_io.dirty = st.dirty;
    struct roba_scroll_field_info info = {0};
    mock_io.get_field_rc = roba_scroll_runtime_get_field(
        ROBA_SCROLL_FIELD_SCALE, &info);
    mock_io.field_current = info.current;
    mock_io.field_saved = info.saved_val;
}

/* Mutate active RAM while flash I/O is supposedly in progress. */
static void mock_io_edit_hook(void) {
    mock_io_observe_enter();
    struct roba_scroll_field_kv edit[] = {
        {ROBA_SCROLL_FIELD_FRICTION, 260},
    };
    mock_io.set_fields_rc = roba_scroll_runtime_set_fields(edit, 1);
}

/* Edit and then restore the value so active equals the saved snapshot
 * again by the time the commit runs. */
static void mock_io_edit_roundtrip_hook(void) {
    mock_io_observe_enter();
    struct roba_scroll_field_kv edit[] = {
        {ROBA_SCROLL_FIELD_FRICTION, 300},
    };
    struct roba_scroll_field_kv restore[] = {
        {ROBA_SCROLL_FIELD_FRICTION, 260},
    };
    mock_io.mid_edit_rc = roba_scroll_runtime_set_fields(edit, 1);
    struct roba_scroll_runtime_status st = {0};
    mock_io.mid_status_rc = roba_scroll_runtime_get_status(&st);
    mock_io.mid_dirty = st.dirty;
    mock_io.set_fields_rc = roba_scroll_runtime_set_fields(restore, 1);
}

static void mock_settings_clear(void) {
    mock_present = 0;
    mock_blob_len = 0;
    mock_save_calls = 0;
    mock_delete_calls = 0;
    mock_save_rc = 0;
    mock_delete_rc = 0;
    mock_last_name[0] = '\0';
    mock_save_hook = NULL;
    mock_delete_hook = NULL;
    memset(mock_blob, 0, sizeof(mock_blob));
    memset(&mock_io, 0, sizeof(mock_io));
    mock_io.field_current = -1;
    mock_io.field_saved = -1;
}

int settings_save_one(const char *name, const void *value, size_t val_len) {
    mock_save_calls++;
    if (name != NULL) {
        snprintf(mock_last_name, sizeof(mock_last_name), "%s", name);
    }
    if (mock_save_rc != 0) return mock_save_rc;
    if (val_len > sizeof(mock_blob)) return -EINVAL;
    memcpy(mock_blob, value, val_len);
    mock_blob_len = val_len;
    mock_present = 1;
    if (mock_save_hook != NULL) mock_save_hook();
    return 0;
}

int settings_delete(const char *name) {
    mock_delete_calls++;
    if (name != NULL) {
        snprintf(mock_last_name, sizeof(mock_last_name), "%s", name);
    }
    if (mock_delete_rc != 0) return mock_delete_rc;
    mock_present = 0;
    mock_blob_len = 0;
    memset(mock_blob, 0, sizeof(mock_blob));
    if (mock_delete_hook != NULL) mock_delete_hook();
    return 0;
}
#endif

static void test_platform_reset(void) {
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

static void test_reset_all(void) {
    test_platform_reset();
#if IS_ENABLED(CONFIG_SETTINGS)
    mock_settings_clear();
#endif
}

static int test_feed_wheel(int32_t value, uint8_t sync,
                           struct input_event *out) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.dev = &roba_test_device_0;
    ev.type = INPUT_EV_REL;
    ev.code = INPUT_REL_WHEEL;
    ev.value = value;
    ev.sync = sync;
    int rc = scroll_inertia_handle_event(&roba_test_device_0, &ev, 0, 0, NULL);
    if (out != NULL) *out = ev;
    return rc;
}

/* ------------------------------------------------------------------ */
/* Expected field metadata (mirrors roba_test_dt.h DT properties)      */
/* ------------------------------------------------------------------ */

struct expected_field {
    uint8_t id;
    int32_t min_val;
    int32_t max_val;
    int32_t default_val;
};

static const struct expected_field expected_fields[ROBA_SCROLL_FIELD_COUNT] = {
    {ROBA_SCROLL_FIELD_SCALE, 1, 1000, P_scale},
    {ROBA_SCROLL_FIELD_SCALE_DIV, 1, 1000, P_scale_div},
    {ROBA_SCROLL_FIELD_ACTIVE_LOW_SPEED_THRESHOLD, 0, 500,
     P_active_low_speed_threshold},
    {ROBA_SCROLL_FIELD_ACTIVE_LOW_SPEED_BOOST, 0, 1000,
     P_active_low_speed_boost},
    {ROBA_SCROLL_FIELD_ACTIVE_LOW_SPEED_EAGER, 0, 1000,
     P_active_low_speed_eager},
    {ROBA_SCROLL_FIELD_GAIN, 0, 1000, P_gain},
    {ROBA_SCROLL_FIELD_BLEND, 0, 1000, P_blend},
    {ROBA_SCROLL_FIELD_START, 1, 500, P_start},
    {ROBA_SCROLL_FIELD_MOVE, 0, 1000, P_move},
    {ROBA_SCROLL_FIELD_MIN_EVENTS, 1, 20, P_min_events},
    {ROBA_SCROLL_FIELD_DECEL_SAMPLES, 0, 20, P_decel_samples},
    {ROBA_SCROLL_FIELD_DECEL_RATIO, 100, 999, P_decel_ratio},
    {ROBA_SCROLL_FIELD_RELEASE_MS, 4, 500, P_release},
    {ROBA_SCROLL_FIELD_FAST, 0, 500, P_fast},
    {ROBA_SCROLL_FIELD_SLOW, 0, 500, P_slow},
    {ROBA_SCROLL_FIELD_DECAY_FAST, 1, 999, P_decay_fast},
    {ROBA_SCROLL_FIELD_DECAY_SLOW, 1, 999, P_decay_slow},
    {ROBA_SCROLL_FIELD_DECAY_TAIL, 1, 999, P_decay_tail},
    {ROBA_SCROLL_FIELD_FRICTION, 0, 5000, P_friction},
    {ROBA_SCROLL_FIELD_STOP, 0, 200, P_stop},
    {ROBA_SCROLL_FIELD_PEAK_DECAY, 1, 1000, P_peak_decay},
    {ROBA_SCROLL_FIELD_AXIS_MODE, 0, 1, P_axis_mode},
    {ROBA_SCROLL_FIELD_SNAP_VERTICAL_SECTOR_DEG, 1, 179,
     P_snap_vertical_sector_deg},
    {ROBA_SCROLL_FIELD_SNAP_ANGLE_OFFSET_DEG, -180, 180,
     P_snap_angle_offset_deg},
    {ROBA_SCROLL_FIELD_SNAP_LOCK_MS, 0, 2000, P_snap_lock_ms},
    {ROBA_SCROLL_FIELD_SNAP_IDLE_MS, 0, 2000, P_snap_idle_ms},
};

static int32_t expected_default(uint8_t id) {
    return expected_fields[id - 1].default_val;
}

/* ------------------------------------------------------------------ */
/* Metadata and set_fields tests                                       */
/* ------------------------------------------------------------------ */

static void test_metadata_defaults(void) {
    printf("-- get_status/get_field metadata and DT defaults\n");
    test_reset_all();
    struct roba_scroll_runtime_status st = {0};
    CHECK_EQ("get_status rc", roba_scroll_runtime_get_status(&st), 0);
    CHECK_EQ("status abi", st.abi_version, ROBA_SCROLL_RUNTIME_ABI_VERSION);
    CHECK_EQ("status field count", st.field_count, ROBA_SCROLL_FIELD_COUNT);
    CHECK_EQ("status has_saved false", st.has_saved, 0);
    CHECK_EQ("status dirty false", st.dirty, 0);
    CHECK_EQ("status settings_supported",
             st.settings_supported, IS_ENABLED(CONFIG_SETTINGS) ? 1 : 0);
    CHECK_EQ("get_status null rejected",
             roba_scroll_runtime_get_status(NULL), -EINVAL);

    for (uint8_t id = 1; id <= ROBA_SCROLL_FIELD_COUNT; id++) {
        struct roba_scroll_field_info info = {0};
        const struct expected_field *exp = &expected_fields[id - 1];
        CHECK_EQ("get_field rc", roba_scroll_runtime_get_field(id, &info), 0);
        CHECK_EQ("field id", info.id, id);
        CHECK_EQ("field min", info.min_val, exp->min_val);
        CHECK_EQ("field max", info.max_val, exp->max_val);
        CHECK_EQ("field default", info.default_val, expected_default(id));
        CHECK_EQ("field current default", info.current, exp->default_val);
        CHECK_EQ("field saved default", info.saved_val, exp->default_val);
    }
    struct roba_scroll_field_info info = {0};
    CHECK_EQ("field id 0 rejected",
             roba_scroll_runtime_get_field(0, &info), -EINVAL);
    CHECK_EQ("field id 27 rejected",
             roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_COUNT + 1, &info),
             -EINVAL);
    CHECK_EQ("get_field null rejected",
             roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_SCALE, NULL),
             -EINVAL);
}

static void test_set_fields_apply_and_derived(void) {
    printf("-- set_fields single/batch apply and derived _fp values\n");
    test_reset_all();
    struct roba_scroll_field_info info = {0};
    struct roba_scroll_runtime_status st = {0};
    struct roba_scroll_field_kv one[] = {
        {ROBA_SCROLL_FIELD_START, 40},
        {ROBA_SCROLL_FIELD_FRICTION, 260},
        {ROBA_SCROLL_FIELD_FAST, 45},
        {ROBA_SCROLL_FIELD_SLOW, 18},
        {ROBA_SCROLL_FIELD_STOP, 9},
    };
    CHECK_EQ("batch set rc", roba_scroll_runtime_set_fields(one, 1), 0);
    CHECK_EQ("start raw", scroll_inertia_data_0.active_cfg.start, 40);
    CHECK_EQ("start_fp derived",
             scroll_inertia_data_0.active_cfg.start_fp, 40 * FP_SCALE);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("dirty after set", st.dirty, 1);
    CHECK_EQ("has_saved after set", st.has_saved, 0);
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_START, &info);
    CHECK_EQ("current reflects set", info.current, 40);
    CHECK_EQ("default unchanged", info.default_val, P_start);
    CHECK_EQ("saved baseline unchanged", info.saved_val, P_start);

    CHECK_EQ("second single set rc", roba_scroll_runtime_set_fields(one + 1, 1), 0);
    CHECK_EQ("friction raw", scroll_inertia_data_0.active_cfg.friction, 260);
    CHECK_EQ("friction_fp formula",
             scroll_inertia_data_0.active_cfg.friction_fp,
             (int32_t)((int64_t)260 * FP_SCALE / 1000));

    CHECK_EQ("remaining batch rc", roba_scroll_runtime_set_fields(one + 2, 3), 0);
    CHECK_EQ("fast raw", scroll_inertia_data_0.active_cfg.fast, 45);
    CHECK_EQ("fast_fp", scroll_inertia_data_0.active_cfg.fast_fp, 45 * FP_SCALE);
    CHECK_EQ("slow raw", scroll_inertia_data_0.active_cfg.slow, 18);
    CHECK_EQ("slow_fp", scroll_inertia_data_0.active_cfg.slow_fp, 18 * FP_SCALE);
    CHECK_EQ("stop raw", scroll_inertia_data_0.active_cfg.stop, 9);
    CHECK_EQ("stop_fp", scroll_inertia_data_0.active_cfg.stop_fp, 9 * FP_SCALE);

    struct roba_scroll_field_kv decay[] = {
        {ROBA_SCROLL_FIELD_GAIN, 350},
        {ROBA_SCROLL_FIELD_BLEND, 650},
        {ROBA_SCROLL_FIELD_DECAY_FAST, 990},
        {ROBA_SCROLL_FIELD_DECAY_SLOW, 982},
        {ROBA_SCROLL_FIELD_DECAY_TAIL, 955},
        {ROBA_SCROLL_FIELD_PEAK_DECAY, 980},
    };
    CHECK_EQ("decay batch rc",
             roba_scroll_runtime_set_fields(decay, sizeof(decay) / sizeof(decay[0])), 0);
    CHECK_EQ("gain", scroll_inertia_data_0.active_cfg.gain, 350);
    CHECK_EQ("blend", scroll_inertia_data_0.active_cfg.blend, 650);
    CHECK_EQ("decay_fast", scroll_inertia_data_0.active_cfg.decay_fast, 990);
    CHECK_EQ("decay_slow", scroll_inertia_data_0.active_cfg.decay_slow, 982);
    CHECK_EQ("decay_tail", scroll_inertia_data_0.active_cfg.decay_tail, 955);
    CHECK_EQ("peak_decay", scroll_inertia_data_0.active_cfg.peak_decay, 980);

    /* Boundary values are accepted. */
    struct roba_scroll_field_kv edges[] = {
        {ROBA_SCROLL_FIELD_SCALE, 1000},
        {ROBA_SCROLL_FIELD_SCALE_DIV, 1},
        {ROBA_SCROLL_FIELD_DECAY_FAST, 999},
        {ROBA_SCROLL_FIELD_DECAY_SLOW, 1},
        {ROBA_SCROLL_FIELD_DECAY_TAIL, 999},
        {ROBA_SCROLL_FIELD_SNAP_ANGLE_OFFSET_DEG, -180},
        {ROBA_SCROLL_FIELD_SNAP_ANGLE_OFFSET_DEG, 180},
        {ROBA_SCROLL_FIELD_SNAP_VERTICAL_SECTOR_DEG, 179},
        {ROBA_SCROLL_FIELD_SNAP_LOCK_MS, 0},
        {ROBA_SCROLL_FIELD_SNAP_IDLE_MS, 2000},
    };
    CHECK_EQ("boundary batch rc",
             roba_scroll_runtime_set_fields(edges, sizeof(edges) / sizeof(edges[0])), 0);
    CHECK_EQ("edge angle last wins",
             scroll_inertia_data_0.active_cfg.axis_lock.angle_offset_deg, 180);
    CHECK_EQ("edge snap idle",
             scroll_inertia_data_0.active_cfg.axis_lock.idle_reset_ms, 2000);

    CHECK_EQ("revert rc", roba_scroll_runtime_revert(), 0);
    CHECK_EQ("revert start", scroll_inertia_data_0.active_cfg.start, P_start);
    CHECK_EQ("revert start_fp", scroll_inertia_data_0.active_cfg.start_fp,
             P_start * FP_SCALE);
    CHECK_EQ("revert friction", scroll_inertia_data_0.active_cfg.friction, P_friction);
    CHECK_EQ("revert friction_fp",
             scroll_inertia_data_0.active_cfg.friction_fp,
             (int32_t)((int64_t)P_friction * FP_SCALE / 1000));
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("revert clears dirty", st.dirty, 0);
}

static void test_set_fields_atomicity(void) {
    printf("-- set_fields validation atomicity\n");
    test_reset_all();
    struct roba_scroll_field_kv good_then_bad_range[] = {
        {ROBA_SCROLL_FIELD_SCALE, 10},
        {ROBA_SCROLL_FIELD_DECAY_FAST, 1000},
    };
    CHECK_EQ("out-of-range batch rejected",
             roba_scroll_runtime_set_fields(good_then_bad_range, 2), -EINVAL);
    CHECK_EQ("rollback scale unchanged",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    CHECK_EQ("rollback decay unchanged",
             scroll_inertia_data_0.active_cfg.decay_fast, P_decay_fast);
    struct roba_scroll_runtime_status st = {0};
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("rollback not dirty", st.dirty, 0);

    struct roba_scroll_field_kv bad_id[] = {
        {ROBA_SCROLL_FIELD_SCALE, 10},
        {0, 5},
    };
    CHECK_EQ("id 0 in batch rejected",
             roba_scroll_runtime_set_fields(bad_id, 2), -EINVAL);
    CHECK_EQ("id 0 rollback", scroll_inertia_data_0.active_cfg.scale, P_scale);
    struct roba_scroll_field_kv bad_high_id[] = {
        {ROBA_SCROLL_FIELD_SCALE, 10},
        {ROBA_SCROLL_FIELD_COUNT + 1, 5},
    };
    CHECK_EQ("id 27 in batch rejected",
             roba_scroll_runtime_set_fields(bad_high_id, 2), -EINVAL);
    CHECK_EQ("id 27 rollback", scroll_inertia_data_0.active_cfg.scale, P_scale);

    struct roba_scroll_field_kv low[] = {
        {ROBA_SCROLL_FIELD_START, 0},
    };
    CHECK_EQ("start below min rejected",
             roba_scroll_runtime_set_fields(low, 1), -EINVAL);
    struct roba_scroll_field_kv high[] = {
        {ROBA_SCROLL_FIELD_SNAP_ANGLE_OFFSET_DEG, -181},
    };
    CHECK_EQ("angle below min rejected",
             roba_scroll_runtime_set_fields(high, 1), -EINVAL);
    CHECK_EQ("null pairs with count rejected",
             roba_scroll_runtime_set_fields(NULL, 1), -EINVAL);
    CHECK_EQ("null pairs with zero count ok",
             roba_scroll_runtime_set_fields(NULL, 0), 0);
}

/* ------------------------------------------------------------------ */
/* State reset on apply                                                */
/* ------------------------------------------------------------------ */

static void prepare_active_coast(void) {
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    test_resolution.wheel = 7;
    test_resolution.hor_wheel = 7;
#endif
    struct input_event out;
    for (int i = 0; i < 5; i++) {
        test_advance_to((int64_t)i * 8);
        test_feed_wheel(-30, i == 4 ? 1 : 0, &out);
    }
    test_advance_to(56);
    CHECK_EQ("prepared coasting state", scroll_inertia_data_0.state, SS_COASTING);
    test_advance_to(64);
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    CHECK_EQ("prepared smooth tick emits nothing yet", test_report_count, 0);
    CHECK_EQ("prepared smooth remainder",
             scroll_inertia_data_0.smooth_rem_y, 8);
#else
    CHECK_EQ("prepared first coast tick", test_report_count, 1);
#endif
    /* Plant extra residue so clearing is observable. */
    scroll_inertia_data_0.accum_y = 77;
    scroll_inertia_data_0.accum_x = -33;
    scroll_inertia_data_0.active_remainder_x = 2;
    scroll_inertia_data_0.active_remainder_y = -3;
    scroll_inertia_data_0.active_direction_x = 1;
    scroll_inertia_data_0.active_direction_y = -1;
}

static void check_state_cleared(const char *label) {
    CHECK_EQ("apply state idle", scroll_inertia_data_0.state, SS_IDLE);
    CHECK_EQ("apply clears vel_y", scroll_inertia_data_0.vel_y, 0);
    CHECK_EQ("apply clears vel_x", scroll_inertia_data_0.vel_x, 0);
    CHECK_EQ("apply clears peak_y", scroll_inertia_data_0.peak_vel_y, 0);
    CHECK_EQ("apply clears peak_x", scroll_inertia_data_0.peak_vel_x, 0);
    CHECK_EQ("apply clears total_movement",
             scroll_inertia_data_0.total_movement, 0);
    CHECK_EQ("apply clears accum_y", scroll_inertia_data_0.accum_y, 0);
    CHECK_EQ("apply clears accum_x", scroll_inertia_data_0.accum_x, 0);
    CHECK_EQ("apply clears active_rem_y",
             scroll_inertia_data_0.active_remainder_y, 0);
    CHECK_EQ("apply clears active_rem_x",
             scroll_inertia_data_0.active_remainder_x, 0);
    CHECK_EQ("apply clears active_dir_y",
             scroll_inertia_data_0.active_direction_y, 0);
    CHECK_EQ("apply clears active_dir_x",
             scroll_inertia_data_0.active_direction_x, 0);
    CHECK_EQ("apply clears axis lock dir",
             scroll_inertia_data_0.axis_lock.direction, ROBA_AXIS_NONE);
    CHECK_EQ("apply clears axis lock events",
             scroll_inertia_data_0.axis_lock.lock_events_remaining, 0);
    CHECK_EQ("apply clears axis pending",
             scroll_inertia_data_0.axis_lock.pending_x, 0);
    CHECK_EQ("apply cancels tick work",
             scroll_inertia_data_0.inertia_tick_work.work.pending, 0);
    CHECK_EQ("apply cancels stop work",
             scroll_inertia_data_0.stop_detect_work.work.pending, 0);
#if IS_ENABLED(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING)
    CHECK_EQ("apply clears smooth_rem_y",
             scroll_inertia_data_0.smooth_rem_y, 0);
    CHECK_EQ("apply clears smooth_rem_x",
             scroll_inertia_data_0.smooth_rem_x, 0);
#endif
    (void)label;
}

static void test_apply_resets_runtime_state(void) {
    printf("-- set_fields/revert/reset clear active coast and residue\n");
    struct roba_scroll_field_kv change[] = {
        {ROBA_SCROLL_FIELD_SCALE, 6},
    };
    test_reset_all();
    prepare_active_coast();
    CHECK_EQ("set during coast rc",
             roba_scroll_runtime_set_fields(change, 1), 0);
    check_state_cleared("set");

    test_reset_all();
    prepare_active_coast();
    CHECK_EQ("revert during coast rc", roba_scroll_runtime_revert(), 0);
    check_state_cleared("revert");

    test_reset_all();
    prepare_active_coast();
    int reset_rc = roba_scroll_runtime_reset();
#if IS_ENABLED(CONFIG_SETTINGS)
    CHECK_EQ("reset rc with settings", reset_rc, 0);
#else
    CHECK_EQ("reset rc without settings", reset_rc, -ENOTSUP);
#endif
    check_state_cleared("reset");
}

/* ------------------------------------------------------------------ */
/* Processor integration: Magic Trackpad fit profiles B / C / E        */
/* ------------------------------------------------------------------ */

struct coast_metrics {
    int reports;
    int64_t total_abs;
    int64_t first_t;
    int64_t last_t;
    int64_t idle_t;
    int32_t vel_at_ticks[6];
    int vel_count;
};

static int64_t abs64(int64_t v) { return v < 0 ? -v : v; }

static void run_flick(int32_t delta, struct coast_metrics *m) {
    memset(m, 0, sizeof(*m));
    struct input_event out;
    int64_t active_total = 0;
    for (int i = 0; i < 5; i++) {
        test_advance_to((int64_t)i * 8);
        test_feed_wheel(delta, i == 4 ? 1 : 0, &out);
        active_total += abs64(out.value);
    }
    int seen = 0;
    for (int64_t t = 40; t <= 6500; t += 8) {
        test_advance_to(t);
        while (seen < test_report_count) {
            const struct test_report *r = &test_reports[seen++];
            if (m->reports == 0) m->first_t = r->t_ms;
            m->last_t = r->t_ms;
            m->reports++;
            m->total_abs += abs64(r->x) + abs64(r->y);
        }
        if (t >= 64 && scroll_inertia_data_0.state == SS_COASTING &&
            m->vel_count < 6) {
            m->vel_at_ticks[m->vel_count++] = scroll_inertia_data_0.vel_y;
        }
        if (t > 56 && scroll_inertia_data_0.state == SS_IDLE) {
            m->idle_t = t;
            break;
        }
    }
    m->total_abs += active_total;
}

static void apply_profile(const char *label,
                          const struct roba_scroll_field_kv *fields,
                          size_t count) {
    test_reset_all();
    int rc = roba_scroll_runtime_set_fields(fields, count);
    CHECK_EQ(label, rc, 0);
}

static struct coast_metrics run_profile_flick(
    const char *label, const struct roba_scroll_field_kv *fields, size_t count) {
    apply_profile(label, fields, count);
    CHECK_EQ("profile dirty flag",
             scroll_inertia_data_0.dirty, 1);
    struct coast_metrics m;
    run_flick(-30, &m);
    return m;
}

static void test_magic_trackpad_profiles(void) {
    printf("-- Magic Trackpad fit B/C/E runtime switch in processor\n");
    struct roba_scroll_field_kv profile_b[] = {
        {ROBA_SCROLL_FIELD_DECAY_FAST, 988},
        {ROBA_SCROLL_FIELD_DECAY_SLOW, 988},
        {ROBA_SCROLL_FIELD_DECAY_TAIL, 988},
        {ROBA_SCROLL_FIELD_FRICTION, 260},
    };
    struct roba_scroll_field_kv profile_c[] = {
        {ROBA_SCROLL_FIELD_DECAY_FAST, 990},
        {ROBA_SCROLL_FIELD_DECAY_SLOW, 990},
        {ROBA_SCROLL_FIELD_DECAY_TAIL, 990},
        {ROBA_SCROLL_FIELD_FRICTION, 320},
    };
    struct roba_scroll_field_kv profile_e[] = {
        {ROBA_SCROLL_FIELD_FAST, 45},
        {ROBA_SCROLL_FIELD_SLOW, 18},
        {ROBA_SCROLL_FIELD_DECAY_FAST, 990},
        {ROBA_SCROLL_FIELD_DECAY_SLOW, 982},
        {ROBA_SCROLL_FIELD_DECAY_TAIL, 955},
        {ROBA_SCROLL_FIELD_FRICTION, 160},
    };

    struct coast_metrics b = run_profile_flick("profile B apply",
                                               profile_b,
                                               sizeof(profile_b) / sizeof(profile_b[0]));
    CHECK_EQ("B friction_fp", scroll_inertia_data_0.active_cfg.friction_fp, 66);
    CHECK_EQ("B decay_fast", scroll_inertia_data_0.active_cfg.decay_fast, 988);
    CHECK_EQ("B decay_slow", scroll_inertia_data_0.active_cfg.decay_slow, 988);
    CHECK_EQ("B decay_tail", scroll_inertia_data_0.active_cfg.decay_tail, 988);

    struct coast_metrics c = run_profile_flick("profile C apply",
                                               profile_c,
                                               sizeof(profile_c) / sizeof(profile_c[0]));
    CHECK_EQ("C friction_fp", scroll_inertia_data_0.active_cfg.friction_fp, 81);
    CHECK_EQ("C decay_fast", scroll_inertia_data_0.active_cfg.decay_fast, 990);

    struct coast_metrics e = run_profile_flick("profile E apply",
                                               profile_e,
                                               sizeof(profile_e) / sizeof(profile_e[0]));
    CHECK_EQ("E friction_fp", scroll_inertia_data_0.active_cfg.friction_fp, 40);
    CHECK_EQ("E fast_fp", scroll_inertia_data_0.active_cfg.fast_fp, 45 * FP_SCALE);
    CHECK_EQ("E slow_fp", scroll_inertia_data_0.active_cfg.slow_fp, 18 * FP_SCALE);
    CHECK_EQ("E decay_fast", scroll_inertia_data_0.active_cfg.decay_fast, 990);
    CHECK_EQ("E decay_slow", scroll_inertia_data_0.active_cfg.decay_slow, 982);
    CHECK_EQ("E decay_tail", scroll_inertia_data_0.active_cfg.decay_tail, 955);

    printf("   B: reports=%d dur=%lld dist=%lld vel=[%d,%d,%d]\n",
           b.reports, (long long)(b.last_t - 56), (long long)b.total_abs,
           b.vel_at_ticks[0], b.vel_at_ticks[1], b.vel_at_ticks[2]);
    printf("   C: reports=%d dur=%lld dist=%lld vel=[%d,%d,%d]\n",
           c.reports, (long long)(c.last_t - 56), (long long)c.total_abs,
           c.vel_at_ticks[0], c.vel_at_ticks[1], c.vel_at_ticks[2]);
    printf("   E: reports=%d dur=%lld dist=%lld vel=[%d,%d,%d]\n",
           e.reports, (long long)(e.last_t - 56), (long long)e.total_abs,
           e.vel_at_ticks[0], e.vel_at_ticks[1], e.vel_at_ticks[2]);

    CHECK_TRUE("B coast produced reports", b.reports == 47 && b.total_abs == 69);
    CHECK_TRUE("C coast produced reports", c.reports == 44 && c.total_abs == 66);
    CHECK_TRUE("E coast produced reports", e.reports == 34 && e.total_abs == 55);
    CHECK_EQ("B coast duration", b.last_t - 56, 472);
    CHECK_EQ("C coast duration", c.last_t - 56, 432);
    CHECK_EQ("E coast duration", e.last_t - 56, 344);
    CHECK_TRUE("B/C/E first-tick decay differs for E",
               e.vel_at_ticks[0] != b.vel_at_ticks[0]);
    CHECK_EQ("B/C initial decay tuned alike",
             b.vel_at_ticks[0], c.vel_at_ticks[0]);
    /* Higher friction C vs B must shorten the coast immediately. */
    CHECK_TRUE("C coast shorter than B", c.last_t < b.last_t);
    CHECK_TRUE("C distance less than B", c.total_abs < b.total_abs);
    /* Profile E's three-zone decay and lower friction must differ from B/C. */
    CHECK_TRUE("E duration differs from B", e.last_t != b.last_t);
    CHECK_TRUE("E distance differs from C", e.total_abs != c.total_abs);

    /* Switching while a coast is active cancels it and the next flick
     * uses the new profile immediately. */
    test_reset_all();
    struct input_event out;
    for (int i = 0; i < 5; i++) {
        test_advance_to((int64_t)i * 8);
        test_feed_wheel(-30, i == 4 ? 1 : 0, &out);
    }
    test_advance_to(56);
    CHECK_EQ("mid-coast state", scroll_inertia_data_0.state, SS_COASTING);
    CHECK_EQ("switch to profile C mid-coast rc",
             roba_scroll_runtime_set_fields(
                 profile_c, sizeof(profile_c) / sizeof(profile_c[0])), 0);
    check_state_cleared("mid-coast");
    /* Restart the virtual clock for the post-switch flick. */
    test_now = 0;
    test_report_count = 0;
    struct coast_metrics c_live;
    run_flick(-30, &c_live);
    CHECK_EQ("live switch report count matches fresh C",
             c_live.reports, c.reports);
    CHECK_EQ("live switch duration matches fresh C",
             c_live.last_t - 56, c.last_t - 56);
    CHECK_EQ("live switch distance matches fresh C",
             c_live.total_abs, c.total_abs);
}

/* ------------------------------------------------------------------ */
/* Settings persistence lifecycle                                      */
/* ------------------------------------------------------------------ */

#if IS_ENABLED(CONFIG_SETTINGS)
static void blob_write_i32(uint8_t *dst, int32_t value) {
    uint32_t u = (uint32_t)value;
    dst[0] = (uint8_t)(u & 0xFFu);
    dst[1] = (uint8_t)((u >> 8) & 0xFFu);
    dst[2] = (uint8_t)((u >> 16) & 0xFFu);
    dst[3] = (uint8_t)((u >> 24) & 0xFFu);
}

static int32_t blob_read_i32(const uint8_t *src) {
    uint32_t u = (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
                 ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
    return (int32_t)u;
}

static void blob_set_field(uint8_t *blob, uint8_t id, int32_t value) {
    blob_write_i32(blob + 4 + (size_t)(id - 1) * 4, value);
}

static void blob_build_defaults(uint8_t *blob) {
    memset(blob, 0, ROBA_SCROLL_SETTINGS_BLOB_SIZE);
    blob[0] = ROBA_SCROLL_SETTINGS_VERSION;
    blob[1] = ROBA_SCROLL_FIELD_COUNT;
    blob[2] = 0;
    blob[3] = 0;
    for (uint8_t id = 1; id <= ROBA_SCROLL_FIELD_COUNT; id++) {
        blob_set_field(blob, id, expected_default(id));
    }
}

struct blob_read_ctx {
    const uint8_t *data;
    size_t len;
    size_t max_read;
};

static ssize_t test_read_blob(void *arg, void *dst, size_t len) {
    struct blob_read_ctx *ctx = arg;
    size_t n = len;
    if (n > ctx->len) n = ctx->len;
    if (n > ctx->max_read) n = ctx->max_read;
    memcpy(dst, ctx->data, n);
    return (ssize_t)n;
}

static int test_load_blob_key(const char *key, const uint8_t *blob,
                              size_t len, size_t max_read) {
    struct blob_read_ctx ctx = {blob, len, max_read};
    return roba_test_settings_handler_roba_scroll.set(key, len,
                                                      test_read_blob, &ctx);
}

static int test_load_blob(const uint8_t *blob, size_t len) {
    return test_load_blob_key("", blob, len, len);
}

static void test_save_load_revert_reset_lifecycle(void) {
    printf("-- save/load/revert/reset lifecycle with settings mock\n");
    test_reset_all();
    struct roba_scroll_field_kv scale6[] = {
        {ROBA_SCROLL_FIELD_SCALE, 6},
    };
    CHECK_EQ("set scale 6", roba_scroll_runtime_set_fields(scale6, 1), 0);
    CHECK_EQ("save rc", roba_scroll_runtime_save(), 0);
    CHECK_EQ("save name", strcmp(mock_last_name, "roba/scroll"), 0);
    CHECK_EQ("save called once", mock_save_calls, 1);
    CHECK_EQ("blob size", mock_blob_len, ROBA_SCROLL_SETTINGS_BLOB_SIZE);
    CHECK_TRUE("mock stored", mock_present == 1);
    CHECK_EQ("blob version", mock_blob[0], ROBA_SCROLL_SETTINGS_VERSION);
    CHECK_EQ("blob field count", mock_blob[1], ROBA_SCROLL_FIELD_COUNT);
    CHECK_EQ("blob reserved lo", mock_blob[2], 0);
    CHECK_EQ("blob reserved hi", mock_blob[3], 0);
    CHECK_EQ("blob scale little endian", blob_read_i32(mock_blob + 4), 6);
    CHECK_EQ("blob friction field",
             blob_read_i32(mock_blob + 4 + (ROBA_SCROLL_FIELD_FRICTION - 1) * 4),
             P_friction);

    struct roba_scroll_runtime_status st = {0};
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("has_saved after save", st.has_saved, 1);
    CHECK_EQ("dirty cleared by save", st.dirty, 0);
    struct roba_scroll_field_info info = {0};
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_SCALE, &info);
    CHECK_EQ("saved scale value", info.saved_val, 6);
    CHECK_EQ("current scale value", info.current, 6);

    /* RAM edit then revert goes back to saved, not DT default. */
    struct roba_scroll_field_kv scale7[] = {
        {ROBA_SCROLL_FIELD_SCALE, 7},
    };
    CHECK_EQ("edit scale 7", roba_scroll_runtime_set_fields(scale7, 1), 0);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("dirty after edit", st.dirty, 1);
    CHECK_EQ("saved_val stays 6 after edit",
             (roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_SCALE, &info),
              info.saved_val), 6);
    CHECK_EQ("revert returns to saved", roba_scroll_runtime_revert(), 0);
    CHECK_EQ("current back to 6", scroll_inertia_data_0.active_cfg.scale, 6);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("dirty false after revert", st.dirty, 0);

    /* Simulated reboot: RAM resets to DT, then load callback restores. */
    test_platform_reset();
    CHECK_EQ("pre-load DT default",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    CHECK_EQ("pre-load has_saved false",
             (roba_scroll_runtime_get_status(&st), st.has_saved), 0);
    CHECK_EQ("load callback rc", test_load_blob(mock_blob, mock_blob_len), 0);
    CHECK_EQ("loaded scale", scroll_inertia_data_0.active_cfg.scale, 6);
    CHECK_EQ("loaded has_saved", (roba_scroll_runtime_get_status(&st),
                                  st.has_saved), 1);
    CHECK_EQ("loaded dirty false", st.dirty, 0);
    CHECK_EQ("loaded saved_val", (roba_scroll_runtime_get_field(
                 ROBA_SCROLL_FIELD_SCALE, &info), info.saved_val), 6);

    /* Reset deletes the key and restores DT defaults. */
    CHECK_EQ("reset rc", roba_scroll_runtime_reset(), 0);
    CHECK_EQ("reset delete name", strcmp(mock_last_name, "roba/scroll"), 0);
    CHECK_EQ("reset deleted mock", mock_present, 0);
    CHECK_EQ("reset active default",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("reset has_saved false", st.has_saved, 0);
    CHECK_EQ("reset dirty false", st.dirty, 0);
    CHECK_EQ("reset saved_val default", (roba_scroll_runtime_get_field(
                 ROBA_SCROLL_FIELD_SCALE, &info), info.saved_val), P_scale);

    /* Saving DT defaults deletes instead of writing flash. */
    mock_save_calls = 0;
    mock_delete_calls = 0;
    CHECK_EQ("save defaults rc", roba_scroll_runtime_save(), 0);
    CHECK_EQ("save defaults no save_one", mock_save_calls, 0);
    CHECK_EQ("save defaults calls delete", mock_delete_calls, 1);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("defaults has_saved false", st.has_saved, 0);
    CHECK_EQ("defaults dirty false", st.dirty, 0);

    /* Storage failures propagate without corrupting saved state. */
    mock_save_rc = -5;
    CHECK_EQ("set scale 8", roba_scroll_runtime_set_fields(scale7, 1), 0);
    CHECK_EQ("failed save rc", roba_scroll_runtime_save(), -5);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("failed save keeps dirty", st.dirty, 1);
    CHECK_EQ("failed save keeps has_saved", st.has_saved, 0);
    CHECK_EQ("failed save keeps saved_val default",
             (roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_SCALE, &info),
              info.saved_val), P_scale);
    mock_save_rc = 0;

    mock_delete_rc = -5;
    CHECK_EQ("revert before delete fail", roba_scroll_runtime_revert(), 0);
    CHECK_EQ("failed defaults save rc", roba_scroll_runtime_save(), -5);
    CHECK_EQ("failed reset delete rc", roba_scroll_runtime_reset(), -5);
    CHECK_EQ("failed reset leaves current",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    mock_delete_rc = 0;
}

static void test_settings_load_validation(void) {
    printf("-- settings load validation: version/size/corruption fallback\n");
    uint8_t blob[ROBA_SCROLL_SETTINGS_BLOB_SIZE];
    struct roba_scroll_runtime_status st = {0};
    struct roba_scroll_field_info info = {0};

    /* Valid blob with profile B values loads. */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_DECAY_FAST, 988);
    blob_set_field(blob, ROBA_SCROLL_FIELD_DECAY_SLOW, 988);
    blob_set_field(blob, ROBA_SCROLL_FIELD_DECAY_TAIL, 988);
    blob_set_field(blob, ROBA_SCROLL_FIELD_FRICTION, 260);
    CHECK_EQ("handler name", strcmp(roba_test_settings_handler_roba_scroll.name,
                                    "roba/scroll"), 0);
    CHECK_EQ("valid load rc", test_load_blob(blob, sizeof(blob)), 0);
    CHECK_EQ("valid load decay", scroll_inertia_data_0.active_cfg.decay_fast, 988);
    CHECK_EQ("valid load friction_fp",
             scroll_inertia_data_0.active_cfg.friction_fp, 66);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("valid load has_saved", st.has_saved, 1);
    CHECK_EQ("valid load saved_val",
             (roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_FRICTION, &info),
              info.saved_val), 260);

    /* NULL key also addresses the exact handler key. */
    test_platform_reset();
    CHECK_EQ("null key valid load", test_load_blob_key(NULL, blob, sizeof(blob),
                                                      sizeof(blob)), 0);
    CHECK_EQ("null key loaded", scroll_inertia_data_0.active_cfg.friction, 260);

    /* Subkey is not ours. */
    test_reset_all();
    CHECK_EQ("subkey returns -ENOENT",
             test_load_blob_key("other", blob, sizeof(blob), sizeof(blob)),
             -ENOENT);
    CHECK_EQ("subkey leaves defaults",
             scroll_inertia_data_0.active_cfg.friction, P_friction);

    /* Version mismatch is ignored. */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_FRICTION, 300);
    blob[0] = ROBA_SCROLL_SETTINGS_VERSION + 1;
    CHECK_EQ("version mismatch rc", test_load_blob(blob, sizeof(blob)), 0);
    CHECK_EQ("version mismatch defaults",
             scroll_inertia_data_0.active_cfg.friction, P_friction);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("version mismatch has_saved false", st.has_saved, 0);

    /* Field count mismatch is ignored. */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_FRICTION, 300);
    blob[1] = ROBA_SCROLL_FIELD_COUNT - 1;
    CHECK_EQ("field count mismatch rc", test_load_blob(blob, sizeof(blob)), 0);
    CHECK_EQ("field count mismatch defaults",
             scroll_inertia_data_0.active_cfg.friction, P_friction);

    /* Nonzero reserved field is ignored as corrupted. */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_SCALE, 9);
    blob[2] = 1;
    CHECK_EQ("reserved mismatch rc", test_load_blob(blob, sizeof(blob)), 0);
    CHECK_EQ("reserved mismatch defaults",
             scroll_inertia_data_0.active_cfg.scale, P_scale);

    /* Size mismatch (too short / too long) is ignored. */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_SCALE, 9);
    CHECK_EQ("short blob rc",
             test_load_blob(blob, ROBA_SCROLL_SETTINGS_BLOB_SIZE - 1), 0);
    CHECK_EQ("short blob defaults",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    uint8_t big[ROBA_SCROLL_SETTINGS_BLOB_SIZE + 4];
    memcpy(big, blob, sizeof(blob));
    memset(big + sizeof(blob), 0, sizeof(big) - sizeof(blob));
    CHECK_EQ("long blob rc", test_load_blob(big, sizeof(big)), 0);
    CHECK_EQ("long blob defaults",
             scroll_inertia_data_0.active_cfg.scale, P_scale);

    /* Short read from storage also falls back to defaults. */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_SCALE, 9);
    CHECK_EQ("short read rc",
             test_load_blob_key("", blob, sizeof(blob), sizeof(blob) - 1), 0);
    CHECK_EQ("short read defaults",
             scroll_inertia_data_0.active_cfg.scale, P_scale);

    /* Any out-of-range value rejects the entire blob (all or nothing). */
    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_SCALE, 9);
    blob_set_field(blob, ROBA_SCROLL_FIELD_FRICTION, 260);
    blob_set_field(blob, ROBA_SCROLL_FIELD_DECAY_FAST, 1000);
    CHECK_EQ("corrupt range rc", test_load_blob(blob, sizeof(blob)), 0);
    CHECK_EQ("corrupt range scale defaults",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    CHECK_EQ("corrupt range friction defaults",
             scroll_inertia_data_0.active_cfg.friction, P_friction);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("corrupt range has_saved false", st.has_saved, 0);

    test_reset_all();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_SNAP_ANGLE_OFFSET_DEG, -181);
    CHECK_EQ("corrupt negative range rc",
             test_load_blob(blob, sizeof(blob)), 0);
    CHECK_EQ("corrupt negative defaults",
             scroll_inertia_data_0.active_cfg.axis_lock.angle_offset_deg,
             P_snap_angle_offset_deg);

    /* Loading also clears an active coast. */
    test_reset_all();
    prepare_active_coast();
    blob_build_defaults(blob);
    blob_set_field(blob, ROBA_SCROLL_FIELD_SCALE, 6);
    CHECK_EQ("load active coast rc", test_load_blob(blob, sizeof(blob)), 0);
    check_state_cleared("load");
    CHECK_EQ("load applied scale", scroll_inertia_data_0.active_cfg.scale, 6);
}

static void test_settings_io_outside_runtime_lock(void) {
    printf("-- save/reset NVS I/O outside runtime_lock and dirty re-eval\n");
    struct roba_scroll_runtime_status st = {0};
    struct roba_scroll_field_info info = {0};
    struct roba_scroll_field_kv scale6[] = {
        {ROBA_SCROLL_FIELD_SCALE, 6},
    };

    /* Write path: the settings hook observes runtime_lock free and is
     * able to read status/field and edit RAM while "flash" runs. */
    test_reset_all();
    CHECK_EQ("prep scale 6", roba_scroll_runtime_set_fields(scale6, 1), 0);
    mock_save_hook = mock_io_edit_hook;
    CHECK_EQ("save hook rc", roba_scroll_runtime_save(), 0);
    mock_save_hook = NULL;
    CHECK_EQ("save hook lock not held", mock_io.lock_held, 0);
    CHECK_EQ("save hook get_status rc", mock_io.get_status_rc, 0);
    CHECK_EQ("save hook has_saved false", mock_io.has_saved, 0);
    CHECK_EQ("save hook dirty true", mock_io.dirty, 1);
    CHECK_EQ("save hook get_field rc", mock_io.get_field_rc, 0);
    CHECK_EQ("save hook field current", mock_io.field_current, 6);
    CHECK_EQ("save hook field saved default", mock_io.field_saved, P_scale);
    CHECK_EQ("save hook set_fields rc", mock_io.set_fields_rc, 0);
    CHECK_EQ("lock free after save",
             scroll_inertia_data_0.runtime_lock.locked, 0);

    /* Commit uses the pre-I/O snapshot and re-evaluates dirty. */
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("post-save has_saved true", st.has_saved, 1);
    CHECK_EQ("post-save dirty true from mid-save edit", st.dirty, 1);
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_SCALE, &info);
    CHECK_EQ("saved scale is snapshot", info.saved_val, 6);
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_FRICTION, &info);
    CHECK_EQ("saved friction is snapshot", info.saved_val, P_friction);
    CHECK_EQ("active friction keeps mid-save edit", info.current, 260);
    CHECK_EQ("blob scale is snapshot", blob_read_i32(mock_blob + 4), 6);
    CHECK_EQ("blob friction is snapshot",
             blob_read_i32(mock_blob + 4 +
                           (ROBA_SCROLL_FIELD_FRICTION - 1) * 4),
             P_friction);

    /* Round-trip mid-I/O edit back to the snapshot clears dirty again. */
    mock_save_hook = mock_io_edit_roundtrip_hook;
    CHECK_EQ("roundtrip save rc", roba_scroll_runtime_save(), 0);
    mock_save_hook = NULL;
    CHECK_EQ("roundtrip hook lock not held", mock_io.lock_held, 0);
    CHECK_EQ("roundtrip hook mid edit rc", mock_io.mid_edit_rc, 0);
    CHECK_EQ("roundtrip hook mid status rc", mock_io.mid_status_rc, 0);
    CHECK_EQ("roundtrip hook mid-I/O dirty", mock_io.mid_dirty, 1);
    CHECK_EQ("roundtrip hook set_fields rc", mock_io.set_fields_rc, 0);
    CHECK_EQ("lock free after roundtrip save",
             scroll_inertia_data_0.runtime_lock.locked, 0);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("roundtrip save has_saved", st.has_saved, 1);
    CHECK_EQ("roundtrip save dirty cleared", st.dirty, 0);
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_FRICTION, &info);
    CHECK_EQ("roundtrip active friction snapshot", info.current, 260);
    CHECK_EQ("roundtrip saved friction", info.saved_val, 260);

    /* Delete path (active == DT defaults): delete runs unlocked and a
     * mid-delete edit leaves RAM dirty against the default baseline. */
    test_reset_all();
    mock_delete_hook = mock_io_edit_hook;
    CHECK_EQ("defaults delete-save rc", roba_scroll_runtime_save(), 0);
    mock_delete_hook = NULL;
    CHECK_EQ("delete hook lock not held", mock_io.lock_held, 0);
    CHECK_EQ("delete hook get_status rc", mock_io.get_status_rc, 0);
    CHECK_EQ("delete hook get_field rc", mock_io.get_field_rc, 0);
    CHECK_EQ("delete hook field current default",
             mock_io.field_current, P_scale);
    CHECK_EQ("delete hook set_fields rc", mock_io.set_fields_rc, 0);
    CHECK_EQ("lock free after delete-save",
             scroll_inertia_data_0.runtime_lock.locked, 0);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("delete-save has_saved false", st.has_saved, 0);
    CHECK_EQ("delete-save dirty true from mid-delete edit", st.dirty, 1);
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_FRICTION, &info);
    CHECK_EQ("delete-save saved default", info.saved_val, P_friction);
    CHECK_EQ("delete-save active edit retained", info.current, 260);

    /* Reset path: delete outside runtime_lock, commit wipes mid-I/O edit. */
    test_reset_all();
    CHECK_EQ("reset prep scale 6", roba_scroll_runtime_set_fields(scale6, 1), 0);
    CHECK_EQ("reset prep save", roba_scroll_runtime_save(), 0);
    mock_delete_hook = mock_io_edit_hook;
    CHECK_EQ("reset with hook rc", roba_scroll_runtime_reset(), 0);
    mock_delete_hook = NULL;
    CHECK_EQ("reset hook lock not held", mock_io.lock_held, 0);
    CHECK_EQ("reset hook get_status rc", mock_io.get_status_rc, 0);
    CHECK_EQ("reset hook has_saved true", mock_io.has_saved, 1);
    CHECK_EQ("reset hook get_field rc", mock_io.get_field_rc, 0);
    CHECK_EQ("reset hook field current saved", mock_io.field_current, 6);
    CHECK_EQ("reset hook set_fields rc", mock_io.set_fields_rc, 0);
    CHECK_EQ("lock free after reset",
             scroll_inertia_data_0.runtime_lock.locked, 0);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("reset has_saved false", st.has_saved, 0);
    CHECK_EQ("reset dirty false", st.dirty, 0);
    roba_scroll_runtime_get_field(ROBA_SCROLL_FIELD_FRICTION, &info);
    CHECK_EQ("reset active friction default", info.current, P_friction);
    CHECK_EQ("reset saved friction default", info.saved_val, P_friction);
    CHECK_EQ("reset active scale default",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    CHECK_EQ("reset delete cleared mock", mock_present, 0);
}

#else /* !CONFIG_SETTINGS */

static void test_settings_unsupported(void) {
    printf("-- save/reset return -ENOTSUP without CONFIG_SETTINGS\n");
    test_reset_all();
    struct roba_scroll_runtime_status st = {0};
    CHECK_EQ("status rc", roba_scroll_runtime_get_status(&st), 0);
    CHECK_EQ("settings_supported false", st.settings_supported, 0);
    struct roba_scroll_field_kv scale6[] = {
        {ROBA_SCROLL_FIELD_SCALE, 6},
    };
    CHECK_EQ("set scale rc", roba_scroll_runtime_set_fields(scale6, 1), 0);
    CHECK_EQ("save rc", roba_scroll_runtime_save(), -ENOTSUP);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("save leaves dirty", st.dirty, 1);
    CHECK_EQ("save leaves active",
             scroll_inertia_data_0.active_cfg.scale, 6);
    CHECK_EQ("revert rc", roba_scroll_runtime_revert(), 0);
    CHECK_EQ("revert restores default",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    CHECK_EQ("set again rc", roba_scroll_runtime_set_fields(scale6, 1), 0);
    CHECK_EQ("reset rc", roba_scroll_runtime_reset(), -ENOTSUP);
    CHECK_EQ("reset still restores default",
             scroll_inertia_data_0.active_cfg.scale, P_scale);
    roba_scroll_runtime_get_status(&st);
    CHECK_EQ("reset clears dirty without settings", st.dirty, 0);
}

#endif

int main(void) {
    printf("roba_scroll runtime tests "
           "(CONFIG_ZMK_POINTING_SMOOTH_SCROLLING=%d, CONFIG_SETTINGS=%d)\n",
           CONFIG_ZMK_POINTING_SMOOTH_SCROLLING, CONFIG_SETTINGS);
    test_metadata_defaults();
    test_set_fields_apply_and_derived();
    test_set_fields_atomicity();
    test_apply_resets_runtime_state();
    test_magic_trackpad_profiles();
#if IS_ENABLED(CONFIG_SETTINGS)
    test_save_load_revert_reset_lifecycle();
    test_settings_load_validation();
    test_settings_io_outside_runtime_lock();
#else
    test_settings_unsupported();
#endif
    printf("\n%d/%d passed\n", test_checks - test_failures, test_checks);
    return test_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
