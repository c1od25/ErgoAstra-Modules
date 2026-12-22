/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "rf24_crypto.h"

#define RF24_WIRELESS_KIND 0xfb
#define SYNC_WIRELESS_SETTINGS 10

struct rf24_wireless_settings {
    uint16_t idle_seconds;
    uint16_t report_hz;
};

/* Calls from Studio are serialized by the RPC dispatcher. */
struct rf24_wireless_settings lab_rf24_wireless_get(void);
int lab_rf24_wireless_save(struct rf24_wireless_settings settings);
bool lab_rf24_wireless_half_confirmed(uint8_t half);

/* Radio owners send and receive; the half persists from a separate thread. */
void lab_rf24_wireless_receive(const uint8_t air[RF24_CRYPT_AIR_LEN],
                               const uint8_t packet[RF24_CRYPT_PT_LEN]);
bool lab_rf24_wireless_reply_step(void);
void lab_rf24_wireless_tx_step(void);
uint32_t lab_rf24_wireless_key_interval_ms(void);
