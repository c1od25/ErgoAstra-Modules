/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zmk/activity.h>

#include "rf24_radio.h"
#include "rf24_crypto.h"
#include "rf24_keymap_sync_codec.h"
#include "rf24_packet.h"
#include "rf24_wireless_settings.h"

#define SETTINGS_KEY "ea3_wireless/config"
#define DEFAULT_IDLE_SECONDS (IS_ENABLED(CONFIG_LAB_RF24_NATIVE_ESB) ? 30 : 300)
#define DEFAULT_REPORT_HZ CONFIG_EA_REPORT_HZ
BUILD_ASSERT(DEFAULT_REPORT_HZ == 125 || DEFAULT_REPORT_HZ == 250 ||
             DEFAULT_REPORT_HZ == 500 || DEFAULT_REPORT_HZ == 1000);
#define MAX_IDLE_SECONDS 3600
#define ORIGIN CONFIG_LAB_RF24_PERIPHERAL_ID
#define REQUEST_INTERVAL_MS 1000
#define CONFIG_BYTES 4
#define REPLY_TAG_OFFSET (RF24_CRYPT_NONCE_LEN + RF24_CRYPT_PT_LEN)

#if RF24_BUFFERED_PRX
#define INITIAL_IDLE_SECONDS DEFAULT_IDLE_SECONDS
#else
#define INITIAL_IDLE_SECONDS (CONFIG_ZMK_IDLE_TIMEOUT / 1000)
#endif

static atomic_t current = ATOMIC_INIT(INITIAL_IDLE_SECONDS | (DEFAULT_REPORT_HZ << 16));
static atomic_t settings_ready;

static struct rf24_wireless_settings decode(const uint8_t *data) {
    uint16_t rate = sys_get_le16(data + 2);
    /* Older firmware encoded the uncapped rate as zero. Keep its idle setting. */
    return (struct rf24_wireless_settings){sys_get_le16(data), rate ? rate : DEFAULT_REPORT_HZ};
}

static bool valid(struct rf24_wireless_settings settings) {
    return settings.idle_seconds <= MAX_IDLE_SECONDS &&
           (settings.report_hz == 125 || settings.report_hz == 250 || settings.report_hz == 500 ||
            settings.report_hz == 1000);
}

static uint32_t pack(struct rf24_wireless_settings settings) {
    return settings.idle_seconds | ((uint32_t)settings.report_hz << 16);
}

static void wireless_packet(uint8_t packet[RF24_CRYPT_PT_LEN], uint8_t half, uint32_t value) {
    memset(packet, 0, RF24_CRYPT_PT_LEN);
    packet[0] = half;
    packet[2] = RF24_WIRELESS_KIND;
    packet[3] = SYNC_WIRELESS_SETTINGS;
    sys_put_le32(value, packet + 4);
}

struct rf24_wireless_settings lab_rf24_wireless_get(void) {
    uint32_t value = atomic_get(&current);
    return (struct rf24_wireless_settings){value & UINT16_MAX, value >> 16};
}

static int settings_set(const char *name, size_t len, settings_read_cb read_cb, void *arg) {
    if (strcmp(name, "config")) {
        return -ENOENT;
    }
    uint8_t data[CONFIG_BYTES];
    if (len != sizeof(data) || read_cb(arg, data, sizeof(data)) != sizeof(data)) {
        return -EINVAL;
    }
    struct rf24_wireless_settings settings = decode(data);
    if (!valid(settings)) {
        return -EINVAL;
    }
    atomic_set(&current, pack(settings));
    return 0;
}

static int wireless_settings_commit(void) {
    atomic_set(&settings_ready, 1);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(rf24_wireless, "ea3_wireless", NULL, settings_set,
                               wireless_settings_commit, NULL);

#if RF24_BUFFERED_PRX
static struct k_spinlock confirmation_lock;
static bool confirmed[2];

struct wireless_reply {
    uint8_t half;
    uint8_t air[RF24_CRYPT_AIR_LEN];
};
K_MSGQ_DEFINE(wireless_replies, sizeof(struct wireless_reply), 2, 4);
#else
K_MSGQ_DEFINE(wireless_updates, sizeof(struct rf24_wireless_settings), 1, 4);
#endif

int lab_rf24_wireless_save(struct rf24_wireless_settings settings) {
    if (!valid(settings)) {
        return -EINVAL;
    }
    if (!atomic_get(&settings_ready)) {
        return -EAGAIN;
    }
    uint32_t value = pack(settings);
    if (value != (uint32_t)atomic_get(&current)) {
        uint8_t data[CONFIG_BYTES];
        sys_put_le32(value, data);
        int ret = settings_save_one(SETTINGS_KEY, data, sizeof(data));
        if (ret) {
            return ret;
        }
    }
#if RF24_BUFFERED_PRX
    /* Require a new report even when the requested values were already saved. */
    k_spinlock_key_t key = k_spin_lock(&confirmation_lock);
    confirmed[0] = false;
    confirmed[1] = false;
#endif
    atomic_set(&current, value);
#if RF24_BUFFERED_PRX
    k_spin_unlock(&confirmation_lock, key);
#endif
    return 0;
}

#if RF24_BUFFERED_PRX
bool lab_rf24_wireless_half_confirmed(uint8_t half) {
    k_spinlock_key_t key = k_spin_lock(&confirmation_lock);
    bool result = half < 2 && confirmed[half];
    k_spin_unlock(&confirmation_lock, key);
    return result;
}

void lab_rf24_wireless_receive(const uint8_t air[RF24_CRYPT_AIR_LEN],
                               const uint8_t packet[RF24_CRYPT_PT_LEN]) {
    uint8_t half = packet[0];
    if (half > 1 || rf24_sync_page(packet) != 0 || !atomic_get(&settings_ready)) {
        return;
    }

    k_spinlock_key_t key = k_spin_lock(&confirmation_lock);
    uint32_t value = atomic_get(&current);
    confirmed[half] = sys_get_le32(packet + 4) == value;
    k_spin_unlock(&confirmation_lock, key);

    /* A settings reply is bound to the authenticated request's nonce, so
     * the receiver needs no local entropy and an old reply cannot roll back a half. */
    struct wireless_reply reply = {.half = half};
    memcpy(reply.air, air, RF24_CRYPT_NONCE_LEN);
    wireless_packet(reply.air + RF24_CRYPT_NONCE_LEN, half, value);
    if (!eap4_command_encode(reply.air) &&
        !k_msgq_put(&wireless_replies, &reply, K_NO_WAIT)) {
        lab_nrf24_sync_wake_radio();
    }
}

bool lab_rf24_wireless_reply_step(void) {
    struct wireless_reply reply;
    if (!k_msgq_get(&wireless_replies, &reply, K_NO_WAIT)) {
        lab_nrf24_sync_reply(reply.half, reply.air, sizeof(reply.air));
        return true;
    }
    return false;
}
#else
uint32_t zmk_activity_idle_timeout_ms(void) {
    return (uint32_t)lab_rf24_wireless_get().idle_seconds * 1000;
}

uint32_t lab_rf24_wireless_key_interval_ms(void) {
    return 1000 / lab_rf24_wireless_get().report_hz;
}

static void wireless_apply(void *a, void *b, void *c) {
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    for (;;) {
        struct rf24_wireless_settings settings;
        if (!k_msgq_get(&wireless_updates, &settings, K_FOREVER)) {
            lab_rf24_wireless_save(settings);
        }
    }
}
K_THREAD_DEFINE(rf24_wireless_apply, 2048, wireless_apply, NULL, NULL, NULL, 10, 0, 0);

void lab_rf24_wireless_tx_step(void) {
    static int64_t last_request = -REQUEST_INTERVAL_MS - 7;
    int64_t now = k_uptime_get();
    if (!atomic_get(&settings_ready) || now - last_request < REQUEST_INTERVAL_MS + ORIGIN * 7) {
        return;
    }
    last_request = now;

    uint8_t packet[RF24_CRYPT_PT_LEN], air[RF24_CRYPT_AIR_LEN];
    wireless_packet(packet, ORIGIN, atomic_get(&current));
    if (lab_rf24_crypto_encrypt(packet, air) || lab_nrf24_send(air, sizeof(air))) {
        return;
    }
    uint8_t response[RF24_CRYPT_AIR_LEN], payload[12];
    if (lab_nrf24_sync_listen(ORIGIN, response, sizeof(response), true) != (int)sizeof(response) ||
        eap4_command_decode(response, air, ORIGIN, SYNC_WIRELESS_SETTINGS, payload)) {
        return;
    }
    struct rf24_wireless_settings settings = decode(payload + 4);
    if (valid(settings) && pack(settings) != (uint32_t)atomic_get(&current)) {
        k_msgq_put(&wireless_updates, &settings, K_NO_WAIT);
    }
}
#endif
