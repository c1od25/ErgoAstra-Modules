/* SPDX-License-Identifier: MIT */
#pragma once
#include "eap4_service.h"

/* ABI of the Studio mailbox. EAP4 owns the wire format and session state.
 * The first 8 bytes are retained as the sync worker's request correlation ID. */
#define RF24_CRYPT_PT_LEN 12u
#define RF24_CRYPT_AIR_LEN 28u
#define RF24_CRYPT_NONCE_LEN 8u

int lab_rf24_crypto_encrypt(const uint8_t packet[12], uint8_t wire[28]);
int lab_rf24_crypto_decrypt(const uint8_t wire[28], uint8_t packet[12]);
int lab_rf24_crypto_encrypt_reply(const uint8_t packet[12], uint8_t wire[28]);
int lab_rf24_crypto_decrypt_reply(const uint8_t wire[28], uint8_t packet[12]);
