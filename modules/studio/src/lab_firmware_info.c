/* SPDX-License-Identifier: MIT */
#include <string.h>
#include <pb_encode.h>
#include <zmk/studio/rpc.h>

#include "firmware_release.h"

static bool encode_text(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    const char *text = *arg;
    return pb_encode_tag_for_field(stream, field) &&
           pb_encode_string(stream, (const uint8_t *)text, strlen(text));
}

static zmk_studio_Response get_ea3_firmware_info(const zmk_studio_Request *req) {
    ARG_UNUSED(req);
    zmk_core_Ea3FirmwareInfo info = {
        .firmware_version = {.funcs.encode = encode_text, .arg = LAB_FIRMWARE_VERSION},
        .firmware_release_date = {.funcs.encode = encode_text, .arg = LAB_FIRMWARE_RELEASE_DATE},
    };
    return ZMK_RPC_RESPONSE(core, get_ea3_firmware_info, info);
}

ZMK_RPC_SUBSYSTEM_HANDLER(core, get_ea3_firmware_info, ZMK_STUDIO_RPC_HANDLER_UNSECURED);
