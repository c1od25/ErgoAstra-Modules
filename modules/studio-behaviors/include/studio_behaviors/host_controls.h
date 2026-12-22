#pragma once
#include <stdint.h>
#include <stdbool.h>
#define ZSB_CLEAR_HOLD_MS 2000
/* Optional application hooks. Defaults use ZMK BLE and no indicator. */
void zsb_host_action(bool clear);
struct zmk_behavior_binding_event;
void zsb_host_clear_hold(struct zmk_behavior_binding_event event, bool pressed);
void zsb_host_feedback(uint8_t feedback, int64_t now);
/* Values 1 and 2 are the public Studio commands. Split feedback starts at 3. */
enum lab_bt_feedback {
    LAB_BT_FEEDBACK_PROFILE_1 = 3,
    LAB_BT_FEEDBACK_PROFILE_2,
    LAB_BT_FEEDBACK_PROFILE_3,
    LAB_BT_FEEDBACK_CLEAR,
};
