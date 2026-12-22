/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <zephyr/sys/util.h>

#define R_CONFIG 0x00U
#define R_EN_AA 0x01U
#define R_EN_RXADDR 0x02U
#define R_SETUP_AW 0x03U
#define R_SETUP_RETR 0x04U
#define R_RF_CH 0x05U
#define R_RF_SETUP 0x06U
#define R_STATUS 0x07U
#define R_TX_ADDR 0x10U
#define R_RX_ADDR_P0 0x0AU
#define R_FEATURE 0x1DU
#define R_DYNPD 0x1CU
#define R_FIFO_STATUS 0x17U
#define R_OBSERVE_TX 0x08U
#define R_RX_PAYLOAD 0x61U
#define CONFIG_PRIM_RX BIT(0)

#define W_TX_PAYLOAD 0xA0U
#define W_TX_PAYLOAD_NO_ACK 0xB0U
#define W_ACK_PAYLOAD(pipe) (0xA8U | ((pipe) & 0x07U))
#define FLUSH_TX 0xE1U
#define FLUSH_RX 0xE2U

#define CONFIG_PWR_UP BIT(1)
#define CONFIG_EN_CRC BIT(3)
#define CONFIG_CRCO BIT(2)
#define CONFIG_MASK_TX_DS BIT(5)
#define CONFIG_MASK_MAX_RT BIT(4)
#define CONFIG_MASK_RX_DR BIT(6)
#define FEATURE_EN_DPL BIT(2)
#define FEATURE_EN_ACK_PAY BIT(1)
#define FEATURE_FLAGS FEATURE_EN_DPL
#define FIFO_TX_FULL BIT(5)
#define R_RX_PL_WID 0x60U

/* Both ESB peers use two-byte CRCs and dynamic payloads. */
#define CONFIG_TX_BASE (CONFIG_PWR_UP | CONFIG_EN_CRC | CONFIG_CRCO | CONFIG_MASK_RX_DR)
#define CONFIG_RX_BASE                                                                             \
    (CONFIG_PWR_UP | CONFIG_EN_CRC | CONFIG_CRCO | CONFIG_PRIM_RX | CONFIG_MASK_TX_DS |            \
     CONFIG_MASK_MAX_RT)

#define STATUS_TX_DS BIT(5)
#define STATUS_MAX_RT BIT(4)
#define STATUS_RX_DR BIT(6)
