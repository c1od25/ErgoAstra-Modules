/* SPDX-License-Identifier: MIT */
#pragma once
#include "eap4_session.h"

/* Management frames fit the existing 28-byte radio mailbox. */
int eap4_service_seal(struct eap4_link *link, const uint8_t packet[12],
                      const uint8_t *request, uint8_t wire[28]);
int eap4_service_open(struct eap4_link *link, const uint8_t wire[28],
                      const uint8_t *request, uint8_t op, uint8_t packet[12]);
int eap4_management_up(const struct eap4_session *s, uint32_t now, uint32_t timeout);
void eap4_management_seen(uint8_t side, uint32_t now);
void eap4_management_down(uint8_t side);
int eap4_command_encode(uint8_t buffer[28]);
int eap4_command_decode(const uint8_t wire[28], const uint8_t request[8],
                        uint8_t side, uint8_t op, uint8_t packet[12]);
