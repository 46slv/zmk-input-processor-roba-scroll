/* Minimal Zephyr settings shim for host-side processor tests.
 * The test file implements settings_save_one/settings_delete and can
 * invoke the static handler through roba_test_settings_handler_<name>. */
#ifndef ROBA_TEST_ZEPHYR_SETTINGS_H
#define ROBA_TEST_ZEPHYR_SETTINGS_H

#include <stddef.h>
#include <sys/types.h>

typedef ssize_t (*settings_read_cb)(void *cb_arg, void *data, size_t len);

int settings_save_one(const char *name, const void *value, size_t val_len);
int settings_delete(const char *name);

struct roba_test_settings_handler {
    const char *name;
    int (*set)(const char *key, size_t len, settings_read_cb read_cb,
               void *cb_arg);
};

#define SETTINGS_STATIC_HANDLER_DEFINE(handler_name, name_str, h_get, h_set, \
                                       h_commit, h_export)                    \
    const struct roba_test_settings_handler                                  \
        roba_test_settings_handler_##handler_name = {                        \
            .name = (name_str),                                              \
            .set = (h_set),                                                  \
        }

#endif
