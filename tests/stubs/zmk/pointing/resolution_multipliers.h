/* Minimal ZMK resolution-multiplier shim for host-side tests. */
#ifndef ROBA_TEST_ZMK_POINTING_RESOLUTION_MULTIPLIERS_H
#define ROBA_TEST_ZMK_POINTING_RESOLUTION_MULTIPLIERS_H

#include <stdint.h>

struct zmk_pointing_resolution_multipliers {
    uint8_t wheel;
    uint8_t hor_wheel;
};

struct zmk_pointing_resolution_multipliers
zmk_pointing_resolution_multipliers_get_current_profile(void);

#endif
