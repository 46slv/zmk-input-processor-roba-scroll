/* Minimal ZMK layer-state-changed event shim for host-side tests. */
#ifndef ROBA_TEST_ZMK_EVENTS_LAYER_STATE_CHANGED_H
#define ROBA_TEST_ZMK_EVENTS_LAYER_STATE_CHANGED_H

#include "zmk/event_manager.h"

struct zmk_layer_state_changed {
    zmk_event_t base;
    uint8_t layer;
    bool state;
};

static inline const struct zmk_layer_state_changed *
as_zmk_layer_state_changed(const zmk_event_t *eh) {
    return (eh && eh->kind == ROBA_TEST_EV_LAYER_STATE_CHANGED)
        ? (const struct zmk_layer_state_changed *)eh : 0;
}

#endif
