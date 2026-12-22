/* SPDX-License-Identifier: MIT */
#include <zmk/activity.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk_feature_trimode/mode.h>

static int mode_activity_listener(const zmk_event_t *eh) {
    const struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);
    enum zmk_activity_state state = ev ? ev->state : zmk_activity_get_state();
    if (state != ZMK_ACTIVITY_ACTIVE) {
        lab_mode_leds_off();
    } else {
        lab_mode_leds_set(lab_mode_current());
    }
    return 0;
}
ZMK_LISTENER(trimode_activity, mode_activity_listener);
ZMK_SUBSCRIPTION(trimode_activity, zmk_activity_state_changed);
