/* Minimal ZMK endpoint-changed event shim for host-side tests. */
#ifndef ROBA_TEST_ZMK_EVENTS_ENDPOINT_CHANGED_H
#define ROBA_TEST_ZMK_EVENTS_ENDPOINT_CHANGED_H

#include "zmk/event_manager.h"

struct zmk_endpoint_changed {
    zmk_event_t base;
};

static inline const struct zmk_endpoint_changed *
as_zmk_endpoint_changed(const zmk_event_t *eh) {
    return (eh && eh->kind == ROBA_TEST_EV_ENDPOINT_CHANGED)
        ? (const struct zmk_endpoint_changed *)eh : 0;
}

#endif
