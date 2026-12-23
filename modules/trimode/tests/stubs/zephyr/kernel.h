#pragma once
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
typedef int64_t k_timeout_t;
struct k_work { void (*handler)(struct k_work *); int pending; };
#define K_WORK_DEFINE(name, fn) struct k_work name = { .handler = fn }
extern int test_submit_error;
static inline int k_work_submit(struct k_work *work) {
    if (test_submit_error) return test_submit_error;
    if (work->pending) return 0;
    work->pending = 1;
    return 1;
}
static inline void test_work_run(struct k_work *work) {
    if (!work->pending) return;
    work->pending = 0;
    work->handler(work);
}
extern int64_t test_now;
static inline int64_t k_uptime_get(void) { return test_now; }
#define ARG_UNUSED(x) (void)(x)
#define __weak __attribute__((weak))
#define APPLICATION 0
#define CONFIG_APPLICATION_INIT_PRIORITY 0
#define SYS_INIT(fn, level, prio)
#ifndef IS_ENABLED
#define IS_ENABLED(x) (x)
#endif
