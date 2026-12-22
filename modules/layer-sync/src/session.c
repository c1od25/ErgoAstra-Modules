/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <mbedtls/cmac.h>
#include <mbedtls/constant_time.h>
#include <mbedtls/platform_util.h>
#include "layer_session.h"

_Static_assert(8 + LS_BYTES + 8 == LS_AIR, "invalid layer frame layout");

static int mac(const uint8_t key[16], const uint8_t *data, size_t len, uint8_t out[16]) {
    const mbedtls_cipher_info_t *aes = mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_128_ECB);
    return aes && !mbedtls_cipher_cmac(aes, key, 128, data, len, out) ? 0 : -EIO;
}

void ls_stop(struct ls_channel *c) {
    ls_close(&c->state);
    mbedtls_ccm_free(&c->ccm);
    mbedtls_platform_zeroize(c->secret, sizeof(c->secret));
    c->phase = LS_STOPPED;
    c->session_id = 0;
    c->tx_counter = 0;
}

int ls_start(struct ls_channel *c, enum ls_product product, struct ls_route route,
             enum ls_node self, const uint8_t key[16], uint32_t now, uint32_t timeout) {
    ls_stop(c);
    bool direct = route.link == LS_DIRECT && route.coordinator == LS_LEFT &&
                  route.follower == LS_RIGHT;
    bool mixed = route.link == LS_MIXED && route.coordinator == LS_DONGLE &&
                 (route.follower == LS_LEFT || route.follower == LS_RIGHT);
    if ((!direct && !mixed) || (self != route.coordinator && self != route.follower) ||
        (product != LS_EA3 && product != LS_EAAIR) || !key || !timeout) {
        return -EINVAL;
    }
    uint8_t domain[8] = {'E', 'A', 'L', 1, product, route.link, route.coordinator, route.follower};
    memcpy(c->domain, domain, sizeof(domain));
    int rc = ls_random(c->local);
    if (!rc) {
        rc = mac(key, domain, sizeof(domain), c->secret);
    }
    if (rc) {
        ls_stop(c);
        return rc;
    }
    c->prx = self == route.coordinator;
    c->started = now;
    c->timeout = timeout;
    c->phase = LS_DISCOVERY;
    return 0;
}

bool ls_tick(struct ls_channel *c, uint32_t now) {
    if (c->phase == LS_STOPPED) {
        return false;
    }
    if (c->phase == LS_ACTIVE) {
        if (c->state.session && !ls_expire(&c->state, now, c->timeout)) {
            return false;
        }
    } else if (now - c->started < c->timeout) {
        return false;
    }
    ls_stop(c);
    return true;
}

/* Purpose 1 authenticates the poller's hello. Response (2), key (3) and ID (4)
 * bind the ordered pair of fresh PTX and PRX challenges. */
static int transcript(struct ls_channel *c, uint8_t purpose, const uint8_t challenge[16],
                      uint8_t result[16]) {
    uint8_t input[33] = {purpose};
    memcpy(input + 1, purpose == 1 ? challenge : (c->prx ? c->peer : c->local), 16);
    if (purpose != 1) {
        memcpy(input + 17, challenge, 16);
    }
    return mac(c->secret, input, purpose == 1 ? 17 : 33, result);
}

static int handshake(struct ls_channel *c, const uint8_t frame[LS_AIR], uint32_t now) {
    bool retry = c->phase == LS_CHALLENGE && !memcmp(c->peer, frame + 8, 16);
    if (c->phase != LS_DISCOVERY && !retry) {
        return -EALREADY;
    }
    uint8_t digest[16];
    int rc = transcript(c, c->prx ? 1 : 2, frame + 8, digest);
    if (rc || mbedtls_ct_memcmp(digest, frame + 24, 8)) {
        return rc ? rc : -EBADMSG;
    }
    if (retry) {
        return 0;
    }
    memcpy(c->peer, frame + 8, 16);
    rc = transcript(c, 3, c->prx ? c->local : c->peer, digest);
    mbedtls_ccm_init(&c->ccm);
    if (!rc && mbedtls_ccm_setkey(&c->ccm, MBEDTLS_CIPHER_ID_AES, digest, 128)) {
        rc = -EIO;
    }
    if (!rc) {
        rc = transcript(c, 4, c->prx ? c->local : c->peer, digest);
    }
    if (!rc) {
        for (unsigned i = 0; i < 8; i++) {
            c->session_id |= (uint64_t)digest[i] << (8 * i);
        }
        if (!c->session_id) {
            rc = -EIO;
        }
    }
    mbedtls_platform_zeroize(digest, sizeof(digest));
    if (rc) {
        ls_stop(c);
        return rc;
    }
    if (c->prx) {
        /* A captured hello cannot take ownership or apply a layer. */
        c->phase = LS_CHALLENGE;
    } else {
        ls_open(&c->state, c->session_id, false, now);
        c->phase = LS_ACTIVE;
    }
    return 0;
}

static void make_nonce(uint8_t nonce[13], bool from_prx, const uint8_t counter[8]) {
    memcpy(nonce, "EAL1", 4);
    nonce[4] = from_prx;
    memcpy(nonce + 5, counter, 8);
}

int ls_send(struct ls_channel *c, uint8_t frame[LS_AIR]) {
    if (c->phase == LS_STOPPED || (c->phase == LS_DISCOVERY && c->prx)) {
        return -EAGAIN;
    }
    if (c->phase != LS_ACTIVE) {
        uint8_t digest[16];
        int rc = transcript(c, c->prx ? 2 : 1, c->local, digest);
        if (rc) {
            return rc;
        }
        memset(frame, 0, 8);
        memcpy(frame + 8, c->local, 16);
        memcpy(frame + 24, digest, 8);
        return 0;
    }
    uint8_t plain[LS_BYTES], nonce[13];
    if (c->tx_counter == UINT64_MAX || !ls_encode(&c->state, plain)) {
        ls_stop(c);
        return -EOVERFLOW;
    }
    c->tx_counter++;
    for (unsigned i = 0; i < 8; i++) {
        frame[i] = c->tx_counter >> (8 * i);
    }
    make_nonce(nonce, c->prx, frame);
    return mbedtls_ccm_encrypt_and_tag(&c->ccm, LS_BYTES, nonce, sizeof(nonce),
                                       c->domain, sizeof(c->domain), plain, frame + 8,
                                       frame + 24, 8) ? -EIO : 0;
}

int ls_accept(struct ls_channel *c, const uint8_t *frame, size_t len, uint32_t received_at) {
    if (len != LS_AIR) {
        return -EMSGSIZE;
    }
    if (ls_tick(c, received_at) || c->phase == LS_STOPPED) {
        return -ENOTCONN;
    }
    uint64_t counter = 0;
    for (unsigned i = 0; i < 8; i++) {
        counter |= (uint64_t)frame[i] << (8 * i);
    }
    if (!counter) {
        return handshake(c, frame, received_at);
    }
    if (c->phase == LS_DISCOVERY || counter <= c->state.rx_counter) {
        return -EALREADY;
    }
    uint8_t plain[LS_BYTES], nonce[13];
    make_nonce(nonce, !c->prx, frame);
    if (mbedtls_ccm_auth_decrypt(&c->ccm, LS_BYTES, nonce, sizeof(nonce),
                                 c->domain, sizeof(c->domain), frame + 8, plain, frame + 24, 8)) {
        return -EBADMSG;
    }
    if (c->phase == LS_CHALLENGE) {
        ls_open(&c->state, c->session_id, true, received_at);
        c->phase = LS_ACTIVE;
    }
    /* The CCM key scopes the inner state machine to this channel incarnation. */
    return ls_receive(&c->state, c->session_id, counter, plain, received_at) ? 0 : -EBADMSG;
}
