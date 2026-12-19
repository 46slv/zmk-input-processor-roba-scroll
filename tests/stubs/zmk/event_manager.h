/* Minimal ZMK event-manager shim for host-side processor tests. */
#ifndef ROBA_TEST_ZMK_EVENT_MANAGER_H
#define ROBA_TEST_ZMK_EVENT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>

enum roba_test_event_kind {
    ROBA_TEST_EV_NONE = 0,
    ROBA_TEST_EV_LAYER_STATE_CHANGED = 1,
    ROBA_TEST_EV_ENDPOINT_CHANGED = 2,
};

typedef struct {
    int kind;
} zmk_event_t;

#define ZMK_LISTENER(name, cb) \
    int (*zmk_listener_##name)(const zmk_event_t *eh) = cb
#define ZMK_SUBSCRIPTION(name, evt) \
    typedef int roba_test_subscription_##name##_##evt##_t

#endif
