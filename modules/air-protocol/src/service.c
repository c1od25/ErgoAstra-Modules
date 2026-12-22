/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include "eap4_service.h"

/* Keep the page number, digest, reset token and the eight data bytes intact.
 * No legacy encryption or legacy MIC travels inside an EAP4 frame. */
static int classify(const uint8_t p[12], bool reply) {
    if (p[2] == 0xfe && !reply) {
        return EAP4_STATUS;
    }
    if (p[2] == 0xf9 && !reply && p[0] == EAP4_RIGHT) {
        return EAP4_POINTER;
    }
    if (p[2] != 0xfb) {
        return -EINVAL;
    }
    switch (p[3] & 15) {
    case 1: case 2: case 8:
        return reply ? -EINVAL : EAP4_KEYMAP;
    case 3: case 4: case 9:
        return reply ? EAP4_KEYMAP : -EINVAL;
    case 10:
        return EAP4_SETTINGS;
    case 11:
        return reply ? EAP4_CONTROL : -EINVAL;
    case 12:
        return EAP4_CONTROL;
    default:
        return -EINVAL;
    }
}

int eap4_service_seal(struct eap4_link *link, const uint8_t p[12],
                      const uint8_t *request, uint8_t wire[28]) {
    bool reply = link->local == EAP4_RECEIVER;
    int type = classify(p, reply);
    if (type < 0 || p[0] != (reply ? link->peer : link->local)) {
        return -EINVAL;
    }
    struct eap4_message m = {.type = type, .subtype = type == EAP4_STATUS, .len = 14};
    bool bound = reply && p[2] == 0xfb && (p[3] == 10 || p[3] == 11);
    if (bound != (request != NULL)) {
        return -EINVAL;
    }
    if (bound) {
        /* These replies always have page zero. Their 6-byte request header
         * includes the direction and full per-epoch request counter. */
        memcpy(m.body, request, 6);
        memcpy(m.body + 6, p + 4, 8);
        m.flags = EAP4_ACK_REQUEST;
    } else {
        memcpy(m.body, p, 12);
    }
    uint8_t buf[32];
    int rc = eap4_seal(link, &m, buf);
    if (rc == 28) {
        memcpy(wire, buf, 28);
        return 0;
    }
    return rc < 0 ? rc : -EMSGSIZE;
}

int eap4_service_open(struct eap4_link *link, const uint8_t wire[28],
                      const uint8_t *request, uint8_t op, uint8_t packet[12]) {
    bool reply = link->local != EAP4_RECEIVER;
    uint8_t side = reply ? link->local : link->peer;
    if (request && (!reply || (op != 10 && op != 11))) {
        return -EINVAL;
    }
    /* A reset probe precedes normal keymap decoding. Do not consume the
     * counter of an unrelated authenticated packet in that probe. */
    if (request && wire[0] != (0x42 | ((op == 10 ? EAP4_SETTINGS : EAP4_CONTROL) << 2))) {
        return -EBADMSG;
    }
    struct eap4_message m;
    int rc = eap4_unseal(link, wire, 28, &m);
    if (rc) {
        return rc;
    }
    uint8_t p[12] = {side, 0, 0xfb, op};
    if (request) {
        if (memcmp(m.body, request, 6)) {
            return -EBADMSG;
        }
        memcpy(p + 4, m.body + 6, 8);
    } else {
        if (m.flags || m.body[12] || m.body[13]) {
            return -EBADMSG;
        }
        memcpy(p, m.body, 12);
    }
    if (p[0] != side || classify(p, reply) != m.type) {
        return -EBADMSG;
    }
    memcpy(packet, p, 12);
    return 0;
}
