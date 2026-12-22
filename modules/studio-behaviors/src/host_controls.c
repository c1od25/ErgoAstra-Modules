/* SPDX-License-Identifier: Apache-2.0 */
#define DT_DRV_COMPAT lab_behavior_bluetooth

#include <drivers/behavior.h>
#include <zephyr/kernel.h>
#include <zmk/behavior.h>

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

enum lab_bt_binding_command {
    LAB_BT_BINDING_NEXT = 1,
    LAB_BT_BINDING_CLEAR = 2,
};

#include <zmk_feature_trimode/mode.h>
#include <studio_behaviors/host_controls.h>
#if IS_ENABLED(CONFIG_ZMK_BLE_HID)
#include <zmk/ble.h>

__weak void zsb_host_action(bool clear) {
    if (clear) {
        zmk_ble_clear_all_bonds();
    } else {
        zmk_ble_prof_next();
    }
}

static struct zmk_behavior_binding_event clear_key;
static bool clear_pending;
static int64_t clear_due_at;

static void clear_held_profiles(struct k_work *work) {
    ARG_UNUSED(work);
    if (!clear_pending || k_uptime_get() < clear_due_at) {
        return;
    }
    clear_pending = false;
    if (lab_mode_current() == LAB_MODE_BLE) {
        zsb_host_action(true);
    }
}

static K_WORK_DELAYABLE_DEFINE(clear_work, clear_held_profiles);

/* Both the legacy host binding and &bt use the same hold and release owner. */
void zsb_host_clear_hold(struct zmk_behavior_binding_event event, bool pressed) {
    if (pressed && !clear_pending) {
        clear_key = event;
        clear_pending = true;
        clear_due_at = k_uptime_get() + ZSB_CLEAR_HOLD_MS;
        k_work_reschedule(&clear_work, K_MSEC(ZSB_CLEAR_HOLD_MS));
    } else if (!pressed && clear_pending && event.position == clear_key.position &&
               event.source == clear_key.source) {
        clear_pending = false;
        k_work_cancel_delayable(&clear_work);
    }
}
#endif

#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && !IS_ENABLED(CONFIG_ZMK_BLE_HID)
#include <zephyr/sys/atomic.h>

__weak void zsb_host_feedback(uint8_t feedback, int64_t now) {}

static atomic_t pending_feedback;

static void show_split_feedback(struct k_work *work) {
    ARG_UNUSED(work);
    enum lab_bt_feedback feedback = atomic_clear(&pending_feedback);
    if (feedback && lab_mode_current() == LAB_MODE_BLE) {
        zsb_host_feedback(feedback, k_uptime_get());
    }
}

static K_WORK_DEFINE(feedback_work, show_split_feedback);
#endif

static int binding_pressed(struct zmk_behavior_binding *binding,
                           struct zmk_behavior_binding_event event) {
    /* In BLE, the left half resolves key positions from both halves. The
     * receiver registers the same device so Studio can save and sync it. */
#if IS_ENABLED(CONFIG_ZMK_BLE_HID)
    if (lab_mode_current() != LAB_MODE_BLE) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    if (binding->param1 == LAB_BT_BINDING_NEXT) {
        zsb_host_action(false);
    } else if (binding->param1 == LAB_BT_BINDING_CLEAR) {
        zsb_host_clear_hold(event, true);
    }
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
    ARG_UNUSED(event);
    if (lab_mode_current() == LAB_MODE_BLE && binding->param1 >= LAB_BT_FEEDBACK_PROFILE_1 &&
        binding->param1 <= LAB_BT_FEEDBACK_CLEAR) {
        atomic_set(&pending_feedback, binding->param1);
        k_work_submit(&feedback_work);
    }
#else
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
#endif
    return ZMK_BEHAVIOR_OPAQUE;
}

static int binding_released(struct zmk_behavior_binding *binding,
                            struct zmk_behavior_binding_event event) {
#if IS_ENABLED(CONFIG_ZMK_BLE_HID)
    if (binding->param1 == LAB_BT_BINDING_CLEAR) {
        zsb_host_clear_hold(event, false);
    }
#else
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
#endif
    return ZMK_BEHAVIOR_OPAQUE;
}

#include <studio_behaviors/register.h>
static const struct behavior_parameter_value_metadata commands[] = {
    ZSB_VALUE(LAB_BT_BINDING_NEXT, "Next Host Slot"),
    ZSB_VALUE(LAB_BT_BINDING_CLEAR, "Clear Host Pairings (Hold 2s)"),
};
static const struct behavior_parameter_metadata_set sets[] = {ZSB_COMMANDS(commands)};
ZSB_REGISTER(sets, binding_pressed, binding_released, BEHAVIOR_LOCALITY_CENTRAL);
#endif
