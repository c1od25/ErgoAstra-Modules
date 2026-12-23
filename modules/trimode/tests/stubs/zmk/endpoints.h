#pragma once
#define ZMK_TRANSPORT_BLE 1
#define ZMK_TRANSPORT_USB 2
extern int test_endpoint;
static inline void zmk_endpoint_set_preferred_transport(int v) { test_endpoint = v; }
