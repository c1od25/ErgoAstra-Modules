/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The radio thread drains input and prepares layer ACKs before calling this.
 * One control transaction at most per pass, rotating first choice on success.
 * The caller rechecks the queue before the next pass. */
struct eap4_schedule {
    uint32_t keymap, settings, deferred;
    bool keymap_first;
};

static inline bool eap4_background(struct eap4_schedule *s, bool urgent,
                                    bool (*keymap)(void), bool (*settings)(void)) {
    if (urgent) {
        s->deferred++;
        return false;
    }
    for (int i = 0; i < 2; ++i) {
        bool first = s->keymap_first;
        s->keymap_first = !first;
        if (first ? keymap() : settings()) {
            if (first) {
                s->keymap++;
            } else {
                s->settings++;
            }
            return true;
        }
    }
    return false;
}
