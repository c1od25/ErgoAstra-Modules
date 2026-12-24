/* SPDX-License-Identifier: MIT */
#define DT_DRV_COMPAT studio_behavior_outputs
#include <dt-bindings/zmk/outputs.h>
#include <studio_behaviors/register.h>
#include <studio_behaviors/outputs.h>

static const struct behavior_parameter_value_metadata commands[] = {
#if IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_ESB_LABEL)
    ZSB_VALUE(OUT_TOG, "Cycle ESB / USB / BLE"),
    ZSB_VALUE(OUT_ESB, "ESB Output"),
#else
    ZSB_VALUE(OUT_TOG, "Cycle 2.4 GHz / USB / BLE"),
    ZSB_VALUE(OUT_RF24, "2.4 GHz Output"),
#endif
    ZSB_VALUE(OUT_USB, "USB Output"),
    ZSB_VALUE(OUT_BLE, "BLE Output"),
    ZSB_VALUE(OUT_BOTH_TOG, "Cycle Both Halves"),
    ZSB_VALUE(OUT_BOTH_USB, "USB Both Halves"),
    ZSB_VALUE(OUT_BOTH_BLE, "BLE Both Halves"),
#if IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_ESB_LABEL)
    ZSB_VALUE(OUT_BOTH_ESB, "ESB Both Halves"),
#else
    ZSB_VALUE(OUT_BOTH_RF24, "2.4 GHz Both Halves"),
#endif
#if IS_ENABLED(CONFIG_ZMK_STUDIO_BEHAVIORS_OUT_NONE)
    ZSB_VALUE(OUT_NONE, "No Output"),
#endif
};
static const struct behavior_parameter_metadata_set sets[] = {ZSB_COMMANDS(commands)};
ZSB_REGISTER(sets, zsb_output_press, zsb_noop, BEHAVIOR_LOCALITY_CENTRAL);

/* Preserve legacy DT IDs and parameter numbering. Forward using the short
 * outputs node name: behavior_mode_local exceeds BLE's 9-byte field. */
static const struct behavior_parameter_value_metadata modes[] = {
    ZSB_VALUE(0, "Cycle"), ZSB_VALUE(1, "2.4 GHz"), ZSB_VALUE(2, "BLE"), ZSB_VALUE(3, "USB"),
};
static const struct behavior_parameter_metadata_set mode_sets[] = {ZSB_COMMANDS(modes)};
static const struct behavior_parameter_metadata mode_metadata = {
    .sets = mode_sets, .sets_len = ARRAY_SIZE(mode_sets)};
static const struct behavior_driver_api mode_driver = {
    .binding_pressed = zsb_output_press, .binding_released = zsb_noop,
    .locality = BEHAVIOR_LOCALITY_CENTRAL, .parameter_metadata = &mode_metadata};
BEHAVIOR_DT_DEFINE(DT_NODELABEL(mode), NULL, NULL, NULL, NULL, POST_KERNEL,
                   CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &mode_driver);
BEHAVIOR_DT_DEFINE(DT_NODELABEL(modelocal), NULL, NULL, NULL, NULL, POST_KERNEL,
                   CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &mode_driver);
