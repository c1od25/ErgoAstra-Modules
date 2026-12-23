#pragma once
#include <stdatomic.h>
#include <stdbool.h>
typedef atomic_int atomic_t;
static inline int atomic_get(const atomic_t *v) { return atomic_load(v); }
static inline int atomic_set(atomic_t *v, int n) { return atomic_exchange(v, n); }
static inline void atomic_clear(atomic_t *v) { atomic_store(v, 0); }
static inline bool atomic_cas(atomic_t *v, int old, int n) {
    return atomic_compare_exchange_strong(v, &old, n);
}
