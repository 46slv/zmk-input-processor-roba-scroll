/* Host-test devicetree configuration for the roba_scroll processor.
 * Defaults mirror the documented trackpad-feel preset; individual P_*
 * macros can be overridden with -D when building the test. */
#ifndef ROBA_TEST_DT_H
#define ROBA_TEST_DT_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "zephyr/device.h"

#ifndef CONFIG_ZMK_POINTING_SMOOTH_SCROLLING
#define CONFIG_ZMK_POINTING_SMOOTH_SCROLLING 0
#endif
#ifndef CONFIG_SETTINGS
#define CONFIG_SETTINGS 0
#endif
#ifndef CONFIG_ROBA_SCROLL_RUNTIME
#define CONFIG_ROBA_SCROLL_RUNTIME 1
#endif
#define CONFIG_ZMK_SPLIT 0
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 0

#define IS_ENABLED(option) (option)

#ifndef P_gain
#define P_gain 500
#endif
#ifndef P_blend
#define P_blend 500
#endif
#ifndef P_start
#define P_start 12
#endif
#ifndef P_move
#define P_move 20
#endif
#ifndef P_release
#define P_release 24
#endif
#ifndef P_fast
#define P_fast 0
#endif
#ifndef P_decay_fast
#define P_decay_fast 990
#endif
#ifndef P_decay_slow
#define P_decay_slow 990
#endif
#ifndef P_slow
#define P_slow 0
#endif
#ifndef P_decay_tail
#define P_decay_tail 990
#endif
#ifndef P_friction
#define P_friction 14
#endif
#ifndef P_stop
#define P_stop 3
#endif
#ifndef P_scale
#define P_scale 4
#endif
#ifndef P_scale_div
#define P_scale_div 60
#endif
#ifndef P_active_low_speed_threshold
#define P_active_low_speed_threshold 20
#endif
#ifndef P_active_low_speed_boost
#define P_active_low_speed_boost 0
#endif
#ifndef P_active_low_speed_eager
#define P_active_low_speed_eager 500
#endif
#ifndef P_limit
#define P_limit 600
#endif
#ifndef P_span
#define P_span 6000
#endif
#ifndef P_tick
#define P_tick 8
#endif
#ifndef P_axis
#define P_axis 0
#endif
#ifndef P_layer
#define P_layer 11
#endif
#ifndef P_swap_mod
#define P_swap_mod 0
#endif
#ifndef P_unlock_mod
#define P_unlock_mod 0
#endif
#ifndef P_min_events
#define P_min_events 4
#endif
#ifndef P_decel_samples
#define P_decel_samples 0
#endif
#ifndef P_decel_ratio
#define P_decel_ratio 850
#endif
#ifndef P_peak_decay
#define P_peak_decay 990
#endif
#ifndef P_gesture_timeout
#define P_gesture_timeout 100
#endif
#ifndef P_suppress_limit
#define P_suppress_limit 50
#endif
#ifndef P_handoff_ms
#define P_handoff_ms 100
#endif
#ifndef P_exact_magnitude
#define P_exact_magnitude 0
#endif
#ifndef P_invert_x
#define P_invert_x 0
#endif
#ifndef P_invert_y
#define P_invert_y 1
#endif
#ifndef P_snap_x_ratio_0
#define P_snap_x_ratio_0 5
#endif
#ifndef P_snap_x_ratio_1
#define P_snap_x_ratio_1 8
#endif
#ifndef P_snap_y_ratio_0
#define P_snap_y_ratio_0 1
#endif
#ifndef P_snap_y_ratio_1
#define P_snap_y_ratio_1 1
#endif
#ifndef P_snap_vertical_sector_deg
#define P_snap_vertical_sector_deg 120
#endif
#ifndef P_snap_angle_offset_deg
#define P_snap_angle_offset_deg 30
#endif
#ifndef P_snap_events
#define P_snap_events 2
#endif
#ifndef P_snap_immediate
#define P_snap_immediate 200
#endif
#ifndef P_snap_lock_ms
#define P_snap_lock_ms 175
#endif
#ifndef P_snap_lock_events
#define P_snap_lock_events 8
#endif
#ifndef P_snap_idle_ms
#define P_snap_idle_ms 175
#endif
#ifndef P_snap_switch
#define P_snap_switch 1
#endif
#ifndef P_axis_mode
#define P_axis_mode 0
#endif

#define DT_INST_PROP(n, prop) P_##prop
#define DT_INST_PROP_BY_IDX(n, prop, idx) P_##prop##_##idx
#define DT_INST_FOREACH_STATUS_OKAY(fn) fn(0)

#define POST_KERNEL 0
#define CONFIG_KERNEL_INIT_PRIORITY_DEFAULT 0

#define DEVICE_DT_INST_DEFINE(n, init_fn, pm, data_, cfg_, level, prio, api_) \
    static struct device roba_test_device_##n = {                              \
        .config = (cfg_),                                                      \
        .data = (data_),                                                       \
        .api = (api_),                                                         \
    };                                                                         \
    static int roba_test_init_##n(void) {                                      \
        memset((data_), 0, sizeof(*(data_)));                                  \
        return init_fn(&roba_test_device_##n);                                 \
    }                                                                          \
    extern int roba_test_device_decl_##n

#endif
