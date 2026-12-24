/* SPDX-License-Identifier: MIT */
#include <rf24_central.h>
#include <zmk/studio/rpc.h>

#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
#include <rf24_keymap_sync.h>
#endif

static zmk_studio_Response get_ea3_sync_status(const zmk_studio_Request *req) {
    ARG_UNUSED(req);
    /* The Studio dispatcher holds the keymap lock, as does RF24 when it
     * changes the saved image or its acknowledgements. */
    zmk_core_Ea3SyncStatus status = {
        .reports_presence = true,
        .left_online = lab_rf24_central_source_seen(0),
        .right_online = lab_rf24_central_source_seen(1),
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
        .keymap_sync_supported = true,
        .left_applied = lab_rf24_sync_half_confirmed(0),
        .right_applied = lab_rf24_sync_half_confirmed(1),
#endif
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_RESET)
        .keymap_reset_supported = true,
        .reset_id = lab_rf24_sync_reset_id(),
        .left_reset = lab_rf24_sync_half_reset_confirmed(0),
        .right_reset = lab_rf24_sync_half_reset_confirmed(1),
#endif
    };
    return ZMK_RPC_RESPONSE(core, get_ea3_sync_status, status);
}

ZMK_RPC_SUBSYSTEM_HANDLER(core, get_ea3_sync_status, ZMK_STUDIO_RPC_HANDLER_SECURED);
