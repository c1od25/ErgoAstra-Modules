/* SPDX-License-Identifier: MIT */
#define DT_DRV_COMPAT studio_behavior_bluetooth
#include <studio_behaviors/register.h>
#include <dt-bindings/zmk/bt.h>
#include <dt-bindings/zmk/studio-behaviors.h>
#include <studio_behaviors/host_controls.h>
#if IS_ENABLED(CONFIG_ZMK_BLE_HID)
#include <zmk/ble.h>
#include <zmk_feature_trimode/mode.h>
BUILD_ASSERT(CONFIG_ZMK_STUDIO_BEHAVIORS_PROFILES <= ZMK_BLE_PROFILE_COUNT);
#endif

static const struct behavior_parameter_value_metadata commands[] = {
    ZSB_VALUE(BT_NXT_CMD, "Next Profile"), ZSB_VALUE(BT_PRV_CMD, "Previous Profile"),
    ZSB_VALUE(BT_CLR_CMD, "Clear Selected Profile"), ZSB_VALUE(BT_CLR_ALL_CMD, "Clear All Profiles"),
    ZSB_VALUE(BT_CLR_ALL_HOLD_CMD, "Clear All Profiles (Hold 2s)"),
};
static const struct behavior_parameter_value_metadata indexed[] = {
    ZSB_VALUE(BT_SEL_CMD, "Select Profile"), ZSB_VALUE(BT_DISC_CMD, "Disconnect Profile"),
};
static const struct behavior_parameter_value_metadata slots[] = {
    {.display_name = "Profile", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_RANGE,
     .range = {.min = 0, .max = CONFIG_ZMK_STUDIO_BEHAVIORS_PROFILES - 1}},
};
static const struct behavior_parameter_metadata_set sets[] = {
    ZSB_COMMANDS(commands),
    {.param1_values = indexed, .param1_values_len = ARRAY_SIZE(indexed),
     .param2_values = slots, .param2_values_len = ARRAY_SIZE(slots)},
};

static int press(struct zmk_behavior_binding *b, struct zmk_behavior_binding_event event) {
#if IS_ENABLED(CONFIG_ZMK_BLE_HID)
    if (lab_mode_current() != LAB_MODE_BLE) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    switch (b->param1) {
    case BT_CLR_CMD: zmk_ble_clear_bonds(); break;
    case BT_CLR_ALL_CMD: zmk_ble_clear_all_bonds(); break;
    case BT_NXT_CMD: zsb_host_action(false); break;
    case BT_CLR_ALL_HOLD_CMD: zsb_host_clear_hold(event, true); break;
    case BT_PRV_CMD: return zmk_ble_prof_prev();
    case BT_SEL_CMD:
    case BT_DISC_CMD:
        if (b->param2 >= CONFIG_ZMK_STUDIO_BEHAVIORS_PROFILES) {
            return -EINVAL;
        }
        return b->param1 == BT_SEL_CMD ? zmk_ble_prof_select(b->param2)
                                       : zmk_ble_prof_disconnect(b->param2);
    default: return -ENOTSUP;
    }
#endif
    return ZMK_BEHAVIOR_OPAQUE;
}
static int release(struct zmk_behavior_binding *b, struct zmk_behavior_binding_event event) {
#if IS_ENABLED(CONFIG_ZMK_BLE_HID)
    if (b->param1 == BT_CLR_ALL_HOLD_CMD) {
        zsb_host_clear_hold(event, false);
    }
#endif
    return ZMK_BEHAVIOR_OPAQUE;
}
ZSB_REGISTER(sets, press, release, BEHAVIOR_LOCALITY_CENTRAL);

static int clear(struct zmk_behavior_binding *b, struct zmk_behavior_binding_event event) {
    struct zmk_behavior_binding cmd = {.param1 = BT_CLR_CMD};
    return press(&cmd, event);
}
static const struct behavior_driver_api clear_driver = {
    .binding_pressed = clear, .binding_released = zsb_noop,
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
    .locality = BEHAVIOR_LOCALITY_CENTRAL};
BEHAVIOR_DT_DEFINE(DT_NODELABEL(bleclr), NULL, NULL, NULL, NULL, POST_KERNEL,
                   CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &clear_driver);
