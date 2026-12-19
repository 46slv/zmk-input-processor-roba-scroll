/* Minimal ZMK input event shim for host-side processor tests. */
#ifndef ROBA_TEST_ZEPHYR_INPUT_H
#define ROBA_TEST_ZEPHYR_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#define INPUT_EV_KEY 0x01
#define INPUT_EV_REL 0x02
#define INPUT_EV_ABS 0x03

#define INPUT_REL_X 0x00
#define INPUT_REL_Y 0x01
#define INPUT_REL_HWHEEL 0x06
#define INPUT_REL_WHEEL 0x08

struct input_event {
    const struct device *dev;
    uint8_t sync;
    uint8_t type;
    uint16_t code;
    int32_t value;
};

#endif
