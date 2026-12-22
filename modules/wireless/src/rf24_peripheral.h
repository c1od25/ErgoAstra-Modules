/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>

/* Idle policy hook (halves only): while ZMK activity is IDLE and no key is
 * held or queued, the RF24 transport stretches its heartbeat so it stops
 * transmitting every KEEPALIVE_MS. Called from the activity listener; safe to
 * call from thread/workqueue context. */
void lab_rf24_peripheral_set_idle(bool idle);
