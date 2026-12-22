/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/ccm.h>

#define EAP4_MAX 32
#define EAP4_BODY 18
#define EAP4_HISTORY 8
#define EAP4_POSITIONS 48

enum eap4_node { EAP4_LEFT, EAP4_RIGHT, EAP4_RECEIVER };
enum eap4_type { EAP4_INPUT = 1, EAP4_SNAPSHOT = 2, EAP4_LAYER = 3, EAP4_CONTROL = 4,
                 EAP4_POINTER = 5, EAP4_STATUS = 6, EAP4_KEYMAP = 7, EAP4_SETTINGS = 8,
                 EAP4_TIME = 11 };
enum eap4_flag { EAP4_MORE = 1, EAP4_ACK_REQUEST = 2 };
enum eap4_layer_kind { EAP4_STATE, EAP4_POLL };

struct eap4_message {
    uint8_t type, subtype, flags, len;
    uint8_t body[EAP4_BODY];
};

/* Zero-initialize. One serialized owner, one peer and one fresh key per session.
 * Never copy, rewind or reopen a used key/prefix pair. */
struct eap4_link {
    mbedtls_ccm_context cipher;
    uint8_t prefix[8], local, peer;
    uint32_t sent, received;
    bool active;
};

int eap4_open(struct eap4_link *link, enum eap4_node local, enum eap4_node peer,
              const uint8_t key[16], const uint8_t prefix[8]);
void eap4_close(struct eap4_link *link);
/* Seal returns the DPL length or a negative errno. Unseal returns zero on success. */
int eap4_seal(struct eap4_link *link, const struct eap4_message *msg, uint8_t out[EAP4_MAX]);
int eap4_unseal(struct eap4_link *link, const uint8_t *frame, size_t len,
                struct eap4_message *msg);

struct eap4_input {
    uint64_t held;
    uint16_t seq, time_ms;
    uint8_t edges[EAP4_HISTORY]; /* Oldest first, position + 1, high bit = pressed. */
};

struct eap4_recovery {
    uint8_t edges[EAP4_HISTORY], count;
    uint64_t changed; /* On history gap only: reconcile these positions to rx->held. */
    bool gap;
};

int eap4_edge(struct eap4_input *tx, unsigned position, bool pressed, uint16_t time_ms);
void eap4_pack(const struct eap4_input *tx, bool snapshot, struct eap4_message *msg);
/* rx starts at the negotiated baseline (zero on a fresh all-up link). */
int eap4_recover(struct eap4_input *rx, const struct eap4_message *msg,
                 struct eap4_recovery *result);
