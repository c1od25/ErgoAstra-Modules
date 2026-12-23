/* SPDX-License-Identifier: MIT */
#pragma once
#include "eap4.h"

enum eap4_product { EAP4_EA3 = 1, EAP4_EAAIR = 2 };
/* Capability bit 1 is reserved. */
enum eap4_capability { EAP4_KEYS = 1, EAP4_FOUR_CHANNEL = 4,
                       EAP4_MANAGEMENT = 8 };
enum eap4_phase { EAP4_OFF, EAP4_WAIT_HELLO, EAP4_HELLO, EAP4_CHALLENGE,
                  EAP4_CONFIRM, EAP4_READY, EAP4_ESTABLISHED };

/* Each epoch needs fresh hardware entropy at both ends. Control frames use
 * class 0, separate from the monotonically counted application packets. */
struct eap4_session {
    struct eap4_link link;
    enum eap4_phase phase;
    uint8_t product, offered, required, agreed;
    uint8_t auth[16], random[16], previous[32], outgoing[32];
};

int eap4_begin(struct eap4_session *s, enum eap4_product product, enum eap4_node local,
               enum eap4_node peer, uint8_t offered, uint8_t required,
               const uint8_t root[16], int (*random_bytes)(uint8_t out[16]));
void eap4_end(struct eap4_session *s);
int eap4_service_link(const struct eap4_session *s, struct eap4_link *service);
int eap4_control(struct eap4_session *s, const uint8_t *frame, size_t len);
int eap4_data(struct eap4_session *s, const uint8_t *frame, size_t len, struct eap4_message *msg);
