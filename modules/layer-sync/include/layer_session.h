/* SPDX-License-Identifier: MIT */
#pragma once

#include <stddef.h>
#include <mbedtls/ccm.h>
#include "layer_probe.h"
#include "layer_sync.h"
#if defined(CONFIG_ERGOASTRA_EAP4)
#include "eap4_session.h"
#endif

enum ls_product { LS_EA3 = 1, LS_EAAIR = 2 };
enum ls_phase { LS_STOPPED, LS_DISCOVERY, LS_CHALLENGE, LS_ACTIVE };

/* Zero-initialize once. Do not copy: ccm owns an allocated cipher context. */
struct ls_channel {
    struct ls_state state;
    enum ls_phase phase;
    bool prx;
    uint32_t started, timeout;
    uint64_t session_id;
#if defined(CONFIG_ERGOASTRA_EAP4)
    struct eap4_session air;
    uint32_t now, last_state;
    uint16_t changed_ms;
#else
    uint64_t tx_counter;
    uint8_t domain[8], secret[16], local[16], peer[16];
    mbedtls_ccm_context ccm;
#endif
};

/* Product entropy provider; must fail closed if a fresh challenge is unavailable. */
int ls_random(uint8_t challenge[16]);
int ls_start(struct ls_channel *c, enum ls_product product, struct ls_route route,
             enum ls_node self, const uint8_t key[16], uint32_t now, uint32_t timeout);
void ls_stop(struct ls_channel *c);
bool ls_tick(struct ls_channel *c, uint32_t now);
int ls_send(struct ls_channel *c, uint8_t frame[LS_AIR]);
int ls_accept(struct ls_channel *c, const uint8_t *frame, size_t len, uint32_t received_at);
