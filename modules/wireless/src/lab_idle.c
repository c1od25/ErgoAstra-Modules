/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * DUAL24/LABS3 half idle policy: when ZMK activity goes idle (default 30 s of
 * no key activity, CONFIG_ZMK_IDLE_TIMEOUT), ask the RF24 transport to slow
 * its heartbeat. Mode LEDs belong to the separate three-mode component.
 *
 * This is the "shallow" sleep tier only: the SoC stays in System ON (CPU WFI)
 * and nothing disconnects, so a key press wakes instantly with no reconnect.
 * Deep sleep / soft off remains opt-in and unimplemented here.
 */
#include <zephyr/kernel.h>
#include <zmk/activity.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>

#include "rf24_peripheral.h"

#if CONFIG_ZMK_TRIMODE_STANDALONE_HALF

static int lab_idle_activity_listener(const zmk_event_t *eh) {
    const struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);
    enum zmk_activity_state state = ev ? ev->state : zmk_activity_get_state();
    bool idle = state != ZMK_ACTIVITY_ACTIVE;

    lab_rf24_peripheral_set_idle(idle);
    return 0;
}

ZMK_LISTENER(lab_idle, lab_idle_activity_listener);
ZMK_SUBSCRIPTION(lab_idle, zmk_activity_state_changed);

#endif /* CONFIG_ZMK_TRIMODE_STANDALONE_HALF */
