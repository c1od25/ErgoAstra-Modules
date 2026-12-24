/* SPDX-License-Identifier: MIT */
#include <rf24_wireless_settings.h>
#include <zmk/studio/rpc.h>

static zmk_studio_Response get_ea3_wireless_settings(const zmk_studio_Request *req) {
    ARG_UNUSED(req);
    struct rf24_wireless_settings settings = lab_rf24_wireless_get();
    zmk_core_Ea3WirelessSettings response = {
        .has_values = true,
        .values = {.idle_seconds = settings.idle_seconds, .report_hz = settings.report_hz},
        .left_applied = lab_rf24_wireless_half_confirmed(0),
        .right_applied = lab_rf24_wireless_half_confirmed(1),
    };
    return ZMK_RPC_RESPONSE(core, get_ea3_wireless_settings, response);
}

static zmk_studio_Response set_ea3_wireless_settings(const zmk_studio_Request *req) {
    const zmk_core_Ea3WirelessValues *values =
        &req->subsystem.core.request_type.set_ea3_wireless_settings;
    if (values->idle_seconds > UINT16_MAX || values->report_hz > UINT16_MAX) {
        return ZMK_RPC_RESPONSE(core, set_ea3_wireless_settings, false);
    }
    struct rf24_wireless_settings settings = {values->idle_seconds, values->report_hz};
    return ZMK_RPC_RESPONSE(core, set_ea3_wireless_settings, lab_rf24_wireless_save(settings) == 0);
}

ZMK_RPC_SUBSYSTEM_HANDLER(core, get_ea3_wireless_settings, ZMK_STUDIO_RPC_HANDLER_SECURED);
ZMK_RPC_SUBSYSTEM_HANDLER(core, set_ea3_wireless_settings, ZMK_STUDIO_RPC_HANDLER_SECURED);
