/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <zephyr/kernel.h>
#include "eap4_service.h"

/* The legacy Studio workers have a 12-byte application ABI. Only their
 * mailbox encryption implementation changes; persistence stays untouched. */
static K_MUTEX_DEFINE(service_lock);
static struct eap4_link links[2];
static uint32_t last_seen[2], lifetime[2];

int eap4_management_up(const struct eap4_session *s, uint32_t now, uint32_t timeout) {
    uint8_t side = s->link.local == EAP4_RECEIVER ? s->link.peer : s->link.local;
    k_mutex_lock(&service_lock, K_FOREVER);
    int rc = eap4_service_link(s, &links[side]);
    if (!rc) {
        last_seen[side] = now;
        lifetime[side] = timeout;
    }
    k_mutex_unlock(&service_lock);
    return rc;
}

void eap4_management_seen(uint8_t side, uint32_t now) {
    k_mutex_lock(&service_lock, K_FOREVER);
    last_seen[side] = now;
    k_mutex_unlock(&service_lock);
}

static bool live(uint8_t side) {
    return links[side].active && k_uptime_get_32() - last_seen[side] < lifetime[side];
}

void eap4_management_down(uint8_t side) {
    k_mutex_lock(&service_lock, K_FOREVER);
    eap4_close(&links[side]);
    k_mutex_unlock(&service_lock);
}

static int encode(const uint8_t *packet, const uint8_t *request, uint8_t *wire) {
    if (packet[0] > 1) {
        return -EINVAL;
    }
    k_mutex_lock(&service_lock, K_FOREVER);
    int rc = live(packet[0]) ? eap4_service_seal(&links[packet[0]], packet, request, wire)
                             : -ENOTCONN;
    k_mutex_unlock(&service_lock);
    return rc;
}

static int decode(const uint8_t *wire, const uint8_t *request, uint8_t side,
                  uint8_t op, uint8_t *packet) {
    if (side > 1) {
        return -EINVAL;
    }
    k_mutex_lock(&service_lock, K_FOREVER);
    int rc = live(side) ? eap4_service_open(&links[side], wire, request, op, packet)
                        : -ENOTCONN;
    k_mutex_unlock(&service_lock);
    return rc;
}

int lab_rf24_crypto_init(void) { return 0; }
int lab_rf24_crypto_encrypt(const uint8_t p[12], uint8_t wire[28]) {
    return encode(p, NULL, wire);
}
int lab_rf24_crypto_encrypt_reply(const uint8_t p[12], uint8_t wire[28]) {
    return encode(p, NULL, wire);
}
int lab_rf24_crypto_decrypt(const uint8_t wire[28], uint8_t p[12]) {
    return decode(wire, NULL, wire[1] >> 6, 0, p);
}
int lab_rf24_crypto_decrypt_reply(const uint8_t wire[28], uint8_t p[12]) {
    return decode(wire, NULL, (wire[1] >> 4) & 3, 0, p);
}
int eap4_command_encode(uint8_t buffer[28]) {
    return encode(buffer + 8, buffer, buffer);
}
int eap4_command_decode(const uint8_t wire[28], const uint8_t request[8],
                        uint8_t side, uint8_t op, uint8_t packet[12]) {
    return decode(wire, request, side, op, packet);
}
