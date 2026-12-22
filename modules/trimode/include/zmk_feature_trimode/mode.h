/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

enum lab_mode {
    LAB_MODE_DONGLE = 0,
    LAB_MODE_BLE = 1,
    LAB_MODE_WIRED = 2,
};

/* Nonblocking requests; ignored while an application is pending/in progress.
 * Dual-role halves also coalesce requests within 500ms of acceptance. */
void lab_mode_set(uint8_t mode);
/* A physical selector can revalidate a queued request on the mode worker. */
void lab_mode_set_checked(uint8_t mode, bool (*still_selected)(uint8_t mode));
void lab_mode_cycle(void);
uint8_t lab_mode_current(void);
/* External indicator hook: called after successful mode/transport application. */
void lab_mode_applied(uint8_t mode);
bool zmk_trimode_rf24_available(void);
bool zmk_split_wired_transport_available(void);
bool zmk_split_bt_transport_available(void);
/* Left host BLE override; other builds use the fork's default hook. */
bool zmk_endpoint_policy_host_ble_available(void);
bool zmk_endpoint_policy_usb_available(void);
bool zmk_endpoint_policy_ble_available(void);
/* DUAL24 left-half mode LEDs (mode_leds.c; defined only when ZMK_TRIMODE_STANDALONE_HALF
 * is set, all call sites are guarded the same way). */
void lab_mode_leds_set(uint8_t mode);
/* Blank all mode LEDs (ZMK idle); lab_mode_leds_set(current) restores. */
void lab_mode_leds_off(void);
