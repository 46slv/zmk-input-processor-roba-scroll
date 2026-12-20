/* Minimal ZMK HID shim for host-side processor tests. */
#ifndef ROBA_TEST_ZMK_HID_H
#define ROBA_TEST_ZMK_HID_H

#include <stdint.h>

void zmk_hid_mouse_scroll_set(int16_t x, int16_t y);
void zmk_hid_mouse_movement_set(int16_t x, int16_t y);
uint32_t zmk_hid_get_explicit_mods(void);

#endif
