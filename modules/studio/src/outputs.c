/* SPDX-License-Identifier: MIT */
#include <string.h>
#include <zephyr/device.h>
#include <dt-bindings/zmk/outputs.h>
#include <zmk/behavior.h>
#if IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_OUT_NONE)
#include <zmk/endpoints.h>
#endif
#include <zmk/keymap.h>
#include <zmk/split/central.h>
#include <zmk/split/role.h>
#include <zmk_feature_trimode/mode.h>
#include <studio_behaviors/outputs.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
#include <zmk/split/bluetooth/peripheral.h>
#endif

/* Zero means an ordinary key. Encode OUT_TOG (zero) as one on the wire. */
static uint8_t selection(const struct zmk_behavior_binding *b) {
    uint32_t command = b->param1;
    bool global = !strcmp(b->behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(mode)));
    if (global || !strcmp(b->behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(modelocal)))) {
        static const uint8_t legacy[] = {OUT_TOG, OUT_RF24, OUT_BLE, OUT_USB};
        return command < ARRAY_SIZE(legacy) ? (legacy[command] + 1) | (global ? ZSB_GLOBAL : 0) : 0;
    }
    if (strcmp(b->behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(out)))) {
        return 0;
    }
    switch (command) {
    case OUT_BOTH_TOG:
    case OUT_BOTH_USB:
    case OUT_BOTH_BLE:
    case OUT_BOTH_ESB:
        return ZSB_GLOBAL | ((command & ~OUT_BOTH_FLAG) + 1);
    case OUT_TOG:
    case OUT_USB:
    case OUT_BLE:
    case OUT_ESB:
#if IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_OUT_NONE)
    case OUT_NONE:
#endif
        return command + 1;
    default:
        return 0;
    }
}

/* Only positions containing &out need an ESB reply window. Resolve through
 * transparent layers in Studio order, including layers activated by the peer. */
uint8_t zsb_output_query(uint32_t position) {
    bool candidate = false, resolved = false;
    uint8_t selected = 0;
    zmk_keymap_lock();
    for (int i = ZMK_KEYMAP_LAYERS_LEN - 1; i >= 0; --i) {
        uint8_t layer = zmk_keymap_layer_index_to_id(i);
        if (layer == ZMK_KEYMAP_LAYER_ID_INVAL) {
            continue;
        }
        const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(layer, position);
        if (!b || !b->behavior_dev || !strcmp(b->behavior_dev, DEVICE_DT_NAME(DT_NODELABEL(trans)))) {
            continue;
        }
        uint8_t value = selection(b);
        candidate |= value != 0;
        if (!resolved && zmk_keymap_layer_active(layer)) {
            selected = value;
            resolved = true;
        }
        if (layer == zmk_keymap_layer_default()) {
            break;
        }
    }
    zmk_keymap_unlock();
    return selected ? selected : (candidate ? ZSB_QUERY_ONLY : 0);
}

void zsb_apply_output(uint8_t value) {
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    switch (value) {
    case OUT_TOG + 1: lab_mode_cycle(); break;
    case OUT_USB + 1: lab_mode_set(LAB_MODE_WIRED); break;
    case OUT_BLE + 1: lab_mode_set(LAB_MODE_BLE); break;
    case OUT_ESB + 1: lab_mode_set(LAB_MODE_DONGLE); break;
#if IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_OUT_NONE)
    case OUT_NONE + 1: zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_NONE); break;
#endif
    }
#endif
}

int zsb_output_press(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    /* ESB uses the authenticated per-press response, not a second local
     * invocation. BLE central sends an invoke command only to the source. */
    if (IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_RADIO) && lab_mode_current() == LAB_MODE_DONGLE) {
        return 0;
    }
    bool local = event.source == ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL;
    uint8_t value = selection(binding);
    bool global = value & ZSB_GLOBAL;
    value &= ~ZSB_GLOBAL;
    if (!value) {
        return -EINVAL;
    }
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
    if (lab_mode_current() == LAB_MODE_BLE && zmk_split_role_is_central() && (global || !local)) {
        struct zmk_behavior_binding cmd = {
            .behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(out)), .param1 = value - 1};
        int rc = zmk_split_central_invoke_behavior(local ? 0 : event.source, &cmd, event, true);
        if (!global) {
            return rc;
        }
    }
    if (lab_mode_current() == LAB_MODE_BLE && !zmk_split_role_is_central() && local &&
        zmk_split_bt_peripheral_is_connected()) {
        return 0;
    }
#endif
    zsb_apply_output(value);
#endif
    return 0;
}
