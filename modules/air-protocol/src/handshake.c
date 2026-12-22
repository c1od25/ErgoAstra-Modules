/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <mbedtls/cmac.h>
#include <mbedtls/constant_time.h>
#include <mbedtls/platform_util.h>
#include "eap4_session.h"

static int cmac(const uint8_t key[16], const uint8_t *p, size_t len, uint8_t out[16]) {
    const mbedtls_cipher_info_t *aes = mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_128_ECB);
    return aes && !mbedtls_cipher_cmac(aes, key, 128, p, len, out) ? 0 : -EIO;
}

/* HELLO is authenticated alone. Each next flight authenticates the previous
 * complete frame and its own first 24 bytes, binding roles and capabilities. */
static int tag(const struct eap4_session *s, const uint8_t *previous, const uint8_t *frame,
               uint8_t out[16]) {
    uint8_t input[57] = {0x41};
    if (previous) {
        memcpy(input + 1, previous, 32);
    }
    memcpy(input + 33, frame, 24);
    return cmac(s->auth, input, sizeof(input), out);
}

static int emit(struct eap4_session *s, enum eap4_phase phase) {
    uint8_t *f = s->outgoing;
    f[0] = 0x40;
    f[1] = (s->link.local << 6) | (s->link.peer << 4) | (phase - EAP4_HELLO);
    f[2] = s->product;
    f[3] = s->offered;
    f[4] = s->required;
    memcpy(f + 8, s->random, 16);
    uint8_t digest[16];
    int rc = tag(s, phase == EAP4_HELLO ? NULL : s->previous, f, digest);
    if (!rc) {
        memcpy(f + 24, digest, 8);
        s->phase = phase;
    }
    return rc;
}

void eap4_end(struct eap4_session *s) {
    eap4_close(&s->link);
    mbedtls_platform_zeroize(s, sizeof(*s));
}

int eap4_begin(struct eap4_session *s, enum eap4_product product, enum eap4_node local,
               enum eap4_node peer, uint8_t offered, uint8_t required,
               const uint8_t root[16], int (*random_bytes)(uint8_t out[16])) {
    if (s->phase != EAP4_OFF) {
        return -EBUSY;
    }
    if ((product != EAP4_EA3 && product != EAP4_EAAIR) || !root || !random_bytes ||
        (unsigned)local > EAP4_RECEIVER || (unsigned)peer > EAP4_RECEIVER ||
        local == peer || !required || (required & ~offered)) {
        return -EINVAL;
    }
    /* The dongle always coordinates a mixed link; left coordinates dual USB. */
    bool prx = local == EAP4_RECEIVER || (local == EAP4_LEFT && peer == EAP4_RIGHT);
    uint8_t domain[] = {'E','A','P','4', 1, product, prx ? peer : local, prx ? local : peer};
    s->link.local = local;
    s->link.peer = peer;
    s->product = product;
    s->offered = offered;
    s->required = required;
    int rc = random_bytes(s->random);
    if (!rc) {
        rc = cmac(root, domain, sizeof(domain), s->auth);
    }
    if (!rc) {
        s->phase = EAP4_WAIT_HELLO;
        if (!prx) {
            rc = emit(s, EAP4_HELLO);
        }
    }
    if (rc) {
        eap4_end(s);
    }
    return rc;
}

static int derive(struct eap4_session *s, const uint8_t *hello, const uint8_t *challenge) {
    uint8_t context[49] = {0x4b}, key[16], prefix[16];
    memcpy(context + 1, hello, 24);
    memcpy(context + 25, challenge, 24);
    int rc = cmac(s->auth, context, sizeof(context), key);
    if (!rc) {
        context[0] = 0x4e;
        rc = cmac(s->auth, context, sizeof(context), prefix);
    }
    if (!rc) {
        rc = eap4_open(&s->link, s->link.local, s->link.peer, key, prefix);
    }
    mbedtls_platform_zeroize(key, sizeof(key));
    mbedtls_platform_zeroize(prefix, sizeof(prefix));
    return rc;
}

/* The configuration worker may run behind the input worker. Give it a
 * distinct key and replay counter; bind both challenges in PTX/PRX order. */
int eap4_service_link(const struct eap4_session *s, struct eap4_link *service) {
    if (s->phase != EAP4_ESTABLISHED || !(s->agreed & EAP4_MANAGEMENT) ||
        (s->link.local != EAP4_RECEIVER && s->link.peer != EAP4_RECEIVER)) {
        return -ENOTCONN;
    }
    bool hub = s->link.local == EAP4_RECEIVER;
    uint8_t context[41] = {0x53}, key[16];
    memcpy(context + 1, s->link.prefix, 8);
    memcpy(context + 9, hub ? s->previous + 8 : s->random, 16);
    memcpy(context + 25, hub ? s->random : s->previous + 8, 16);
    int rc = cmac(s->auth, context, sizeof(context), key);
    if (!rc) {
        rc = eap4_open(service, s->link.local, s->link.peer, key, s->link.prefix);
    }
    mbedtls_platform_zeroize(key, sizeof(key));
    return rc;
}

int eap4_control(struct eap4_session *s, const uint8_t *f, size_t len) {
    if (len != EAP4_MAX) {
        return -EMSGSIZE;
    }
    if (s->phase == EAP4_OFF || s->phase == EAP4_ESTABLISHED) {
        return -EALREADY;
    }
    if (f[0] != 0x40 || f[2] != s->product || f[5] || f[6] || f[7] ||
        (f[1] >> 4) != ((s->link.peer << 2) | s->link.local)) {
        return -EBADMSG;
    }
    /* Return the cached response on a lost ACK, never derive/reset twice. */
    if (!memcmp(f, s->previous, EAP4_MAX)) {
        return 0;
    }
    enum eap4_phase flight = EAP4_HELLO + (f[1] & 15);
    if (flight > EAP4_READY || flight != s->phase + 1) {
        return -EBADMSG;
    }
    uint8_t digest[16];
    int rc = tag(s, flight == EAP4_HELLO ? NULL : s->outgoing, f, digest);
    if (rc || mbedtls_ct_memcmp(digest, f + 24, 8)) {
        return rc ? rc : -EBADMSG;
    }
    if (!f[4] || (f[4] & ~f[3]) || (f[4] & ~s->offered) || (s->required & ~f[3])) {
        return -ENOTSUP;
    }
    if (flight >= EAP4_CONFIRM && memcmp(f + 2, s->previous + 2, 22)) {
        return -EBADMSG;
    }
    s->agreed = f[3] & s->offered;
    if (flight == EAP4_CHALLENGE) {
        rc = derive(s, s->outgoing, f);
    }
    memcpy(s->previous, f, EAP4_MAX);
    if (!rc && flight == EAP4_READY) {
        s->phase = EAP4_ESTABLISHED;
    } else if (!rc) {
        rc = emit(s, flight + 1);
        if (!rc && flight == EAP4_HELLO) {
            rc = derive(s, f, s->outgoing);
        }
    }
    if (rc) {
        eap4_end(s);
    }
    return rc;
}

int eap4_data(struct eap4_session *s, const uint8_t *f, size_t len, struct eap4_message *msg) {
    if (s->phase != EAP4_READY && s->phase != EAP4_ESTABLISHED) {
        return -ENOTCONN;
    }
    int rc = eap4_unseal(&s->link, f, len, msg);
    if (!rc) {
        s->phase = EAP4_ESTABLISHED;
    }
    return rc;
}
