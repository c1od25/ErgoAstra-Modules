/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include "eap4.h"

#define VERSION 0x40u
#define AAD 6u
#define TAG 8u
_Static_assert(AAD + EAP4_BODY + TAG == EAP4_MAX, "invalid ESB frame size");

static bool supported(const struct eap4_message *m) {
    if (m->flags & ~EAP4_ACK_REQUEST) {
        return false; /* No fragmented business types in this profile. */
    }
    switch (m->type) {
    case EAP4_INPUT:
        return m->subtype <= 1 && m->len >= 10 && m->len <= EAP4_BODY;
    case EAP4_SNAPSHOT:
        return !m->subtype && m->len == 10;
    case EAP4_LAYER:
        return (m->subtype == EAP4_STATE && m->len == EAP4_BODY) ||
               (m->subtype == EAP4_POLL && !m->len);
    case EAP4_STATUS:
        return (!m->subtype && m->len == 2) || (m->subtype == 1 && m->len == 14);
    case EAP4_CONTROL:
    case EAP4_POINTER:
    case EAP4_KEYMAP:
    case EAP4_SETTINGS:
        return !m->subtype && m->len == 14;
    case EAP4_TIME:
        return !m->subtype && m->len == 12;
    default:
        return false;
    }
}

int eap4_open(struct eap4_link *link, enum eap4_node local, enum eap4_node peer,
              const uint8_t key[16], const uint8_t prefix[8]) {
    if (link->active) {
        return -EBUSY;
    }
    if ((unsigned)local > EAP4_RECEIVER || (unsigned)peer > EAP4_RECEIVER ||
        local == peer || !key || !prefix) {
        return -EINVAL;
    }
    mbedtls_ccm_init(&link->cipher);
    if (mbedtls_ccm_setkey(&link->cipher, MBEDTLS_CIPHER_ID_AES, key, 128)) {
        mbedtls_ccm_free(&link->cipher);
        return -EIO;
    }
    memcpy(link->prefix, prefix, sizeof(link->prefix));
    link->local = local;
    link->peer = peer;
    link->sent = link->received = 0;
    link->active = true;
    return 0;
}

void eap4_close(struct eap4_link *link) {
    mbedtls_ccm_free(&link->cipher);
    link->active = false;
}

static void nonce_for(const struct eap4_link *link, const uint8_t *frame, uint8_t nonce[13]) {
    memcpy(nonce, link->prefix, 8);
    nonce[8] = frame[1] >> 4; /* Ordered endpoints separate the two directions. */
    memcpy(nonce + 9, frame + 2, 4);
}

int eap4_seal(struct eap4_link *link, const struct eap4_message *msg, uint8_t out[EAP4_MAX]) {
    if (!link->active) {
        return -ENOTCONN;
    }
    if (!supported(msg)) {
        return -EINVAL;
    }
    if (link->sent == UINT32_MAX) {
        return -EOVERFLOW;
    }
    out[0] = VERSION | (msg->type << 2) | msg->flags;
    out[1] = (link->local << 6) | (link->peer << 4) | msg->subtype;
    link->sent++;
    for (unsigned i = 0; i < 4; i++) {
        out[2 + i] = link->sent >> (8 * i);
    }
    uint8_t nonce[13];
    nonce_for(link, out, nonce);
    if (mbedtls_ccm_encrypt_and_tag(&link->cipher, msg->len, nonce, sizeof(nonce), out, AAD,
                                    msg->body, out + AAD, out + AAD + msg->len, TAG)) {
        return -EIO;
    }
    return AAD + msg->len + TAG;
}

int eap4_unseal(struct eap4_link *link, const uint8_t *frame, size_t len,
                struct eap4_message *msg) {
    if (!link->active) {
        return -ENOTCONN;
    }
    if (len < AAD + TAG || len > EAP4_MAX) {
        return -EMSGSIZE;
    }
    if ((frame[0] & 0xc0) != VERSION || (frame[1] >> 4) != ((link->peer << 2) | link->local)) {
        return -EBADMSG;
    }
    uint32_t counter = 0;
    for (unsigned i = 0; i < 4; i++) {
        counter |= (uint32_t)frame[2 + i] << (8 * i);
    }
    if (counter <= link->received) {
        return -EALREADY;
    }
    struct eap4_message candidate = {
        .type = (frame[0] >> 2) & 15, .subtype = frame[1] & 15,
        .flags = frame[0] & 3, .len = len - AAD - TAG,
    };
    uint8_t nonce[13];
    nonce_for(link, frame, nonce);
    if (mbedtls_ccm_auth_decrypt(&link->cipher, candidate.len, nonce, sizeof(nonce),
                                 frame, AAD, frame + AAD, candidate.body, frame + len - TAG, TAG) ||
        !supported(&candidate)) {
        return -EBADMSG;
    }
    link->received = counter;
    *msg = candidate;
    return 0;
}
