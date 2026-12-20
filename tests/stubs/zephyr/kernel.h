/* Minimal Zephyr workqueue/kernel shim for host-side processor tests.
 * The test file implements these hooks with a deterministic virtual clock. */
#ifndef ROBA_TEST_ZEPHYR_KERNEL_H
#define ROBA_TEST_ZEPHYR_KERNEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct k_work;
typedef void (*k_work_handler_t)(struct k_work *work);

struct k_work {
    k_work_handler_t cb;
    int64_t due_ms;
    int pending;
    int seq;
};

struct k_work_delayable {
    struct k_work work;
};

#define CONTAINER_OF(ptr, type, member) \
    ((type *)(void *)((char *)(ptr) - offsetof(type, member)))

#define K_MSEC(ms) ((int64_t)(ms))

int64_t k_uptime_get(void);
int k_work_init_delayable(struct k_work_delayable *dwork,
                          k_work_handler_t handler);
int k_work_schedule(struct k_work_delayable *dwork, int64_t delay_ms);
int k_work_reschedule(struct k_work_delayable *dwork, int64_t delay_ms);
int k_work_cancel_delayable(struct k_work_delayable *dwork);

struct k_mutex {
    int locked;
};

#define K_FOREVER (-1)
#define K_NO_WAIT 0

#define Z_MUTEX_INITIALIZER(name) { 0 }

static inline int k_mutex_init(struct k_mutex *mutex) {
    mutex->locked = 0;
    return 0;
}

static inline int k_mutex_lock(struct k_mutex *mutex, int timeout) {
    (void)timeout;
    mutex->locked = 1;
    return 0;
}

static inline int k_mutex_unlock(struct k_mutex *mutex) {
    mutex->locked = 0;
    return 0;
}

static inline struct k_work_delayable *
k_work_delayable_from_work(struct k_work *work) {
    return CONTAINER_OF(work, struct k_work_delayable, work);
}

#endif
