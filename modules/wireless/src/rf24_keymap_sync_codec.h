/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define RF24_SYNC_KIND 0xfb
#define RF24_SYNC_LEGACY_KIND 0xfc
#define RF24_SYNC_SCHEMA 1
#define RF24_SYNC_MAGIC 0x314b3345u
#define RF24_SYNC_RECORD_BYTES 20

enum rf24_sync_op {
    SYNC_PING = 1,
    SYNC_PULL,
    SYNC_INFO,
    SYNC_DATA,
    SYNC_BLOCK = 8,
    SYNC_BLOCK_HASH,
    SYNC_RESET = 11,
};
#define RF24_SYNC_CAP_DELTA 1
#define RF24_SYNC_APPLIED 1
#define RF24_SYNC_RESET_APPLIED 2
#define RF24_SYNC_CAN_RESET 4
#define RF24_SYNC_BLOCK_PAGES 16
struct rf24_sync_record {
    uint32_t clock;
    uint8_t origin;
    uint8_t reserved[3];
    uint32_t behavior;
    uint32_t param1;
    uint32_t param2;
};
_Static_assert(sizeof(struct rf24_sync_record) == RF24_SYNC_RECORD_BYTES, "wire record");

static inline uint16_t rf24_sync_page(const uint8_t pkt[12]) {
    return pkt[1] | ((uint16_t)(pkt[3] >> 4) << 8);
}
static inline void rf24_sync_packet(uint8_t pkt[12], uint8_t src, uint8_t op, uint16_t page) {
    memset(pkt, 0, 12);
    pkt[0] = src;
    pkt[1] = page;
    pkt[2] = RF24_SYNC_KIND;
    pkt[3] = op | ((page >> 8) << 4);
}
/* Sequential receiver: lost/out-of-order pages never advance the cursor;
 * retransmissions are idempotent. CRC/schema validation precedes application. */
static inline bool rf24_sync_receive_page(uint8_t *dst, size_t size, uint16_t *next, uint16_t page,
                                         const uint8_t data[8]) {
    if (page != *next || (size_t)page * 8 + 8 > size) {
        return false;
    }
    memcpy(dst + (size_t)page * 8, data, 8);
    (*next)++;
    return true;
}
