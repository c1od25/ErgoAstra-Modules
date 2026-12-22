/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rf24_crypto.h"
/* Only the existing radio owner calls these; no settings or keymap lock here. */
void lab_rf24_sync_tx_step(void);
bool lab_rf24_sync_reply_step(void);
void lab_rf24_sync_receive_request(const uint8_t pkt[12], const uint8_t air[RF24_CRYPT_AIR_LEN]);
/* A half has queued a configuration request for its radio owner. */
void lab_rf24_sync_wake_tx(void);
/* True only after this half reports applying the receiver's current image. */
bool lab_rf24_sync_half_confirmed(uint8_t half);
bool lab_rf24_sync_half_reset_confirmed(uint8_t half);
uint32_t lab_rf24_sync_reset_id(void);

/* Studio reset callback, under the keymap lock and before restoring stock. */
void lab_rf24_sync_prepare_settings_reset(void);
