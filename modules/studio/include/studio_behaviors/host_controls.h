#pragma once
#include <stdint.h>
#include <stdbool.h>
#define ZSB_CLEAR_HOLD_MS 2000
/* Optional application hooks. Defaults use ZMK BLE and no indicator. */
void zsb_host_action(bool clear);
struct zmk_behavior_binding_event;
void zsb_host_clear_hold(struct zmk_behavior_binding_event event, bool pressed);
