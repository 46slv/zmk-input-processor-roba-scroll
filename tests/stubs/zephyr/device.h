/* Minimal Zephyr device shim for host-side processor tests. */
#ifndef ROBA_TEST_ZEPHYR_DEVICE_H
#define ROBA_TEST_ZEPHYR_DEVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct device {
    const void *config;
    void *data;
    const void *api;
};

#endif
