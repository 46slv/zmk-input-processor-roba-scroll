/* Minimal ZMK keymap shim for host-side processor tests. */
#ifndef ROBA_TEST_ZMK_KEYMAP_H
#define ROBA_TEST_ZMK_KEYMAP_H

#include <stdbool.h>

bool zmk_keymap_layer_active(int layer);

#endif
