#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <zmk_feature_trimode/mode.h>
#include <zmk/endpoints.h>
#if CONFIG_ZMK_TRIMODE_STANDALONE_HALF
#ifndef CONFIG_ZMK_SPLIT_DUAL_ROLE
#define CONFIG_ZMK_SPLIT_DUAL_ROLE 1
#endif
#endif
#include "src/mode_manager.c"

int64_t test_now;
int test_saved_count, test_central, test_endpoint;
uint8_t test_saved_mode;
int test_submit_error, test_role_error, test_reconciles, test_clears;
static bool test_reenter;
bool zmk_split_role_is_central(void) { return test_central; }
int zmk_split_role_set_central(bool v) {
    if (test_role_error) return test_role_error;
    if (test_central && !v) {
#if LAB_MODE_HOST_GATE
        assert(zmk_endpoint_policy_host_ble_available());
#endif
        test_clears++;
    }
    test_central = v;
    return 0;
}
int zmk_split_central_transport_refresh(void) {
    if (test_reenter) lab_mode_set(LAB_MODE_BLE);
    return 0;
}
int zmk_split_peripheral_transport_refresh(void) { return 0; }
void zmk_ble_reconcile_host_mode(void) {
#if LAB_MODE_HOST_GATE
    assert(zmk_endpoint_policy_host_ble_available() == (lab_mode_current() != LAB_MODE_DONGLE));
#endif
    test_reconciles++;
}
void lab_mode_leds_set(uint8_t mode) { (void)mode; }

static int read_mode(void *arg, void *dst, size_t len) {
    if (len != 1) return -1;
    *(uint8_t *)dst = *(uint8_t *)arg;
    return 1;
}

static void drain(void) { test_work_run(&mode_work); }
static bool detent_selected(uint8_t mode) { return mode == LAB_MODE_DONGLE; }
static void set(uint8_t mode) { test_now += 501; lab_mode_set(mode); drain(); }
static void cycle(void) { test_now += 501; lab_mode_cycle(); drain(); }
static void expect(uint8_t mode, int central, int wired, int rf) {
    if (lab_mode_current() != mode) {
        fprintf(stderr, "mode: expected %u, got %u\n", mode, lab_mode_current());
    }
    assert(lab_mode_current() == mode);
    assert(test_central == central);
    assert(zmk_split_wired_transport_available() == wired);
    assert(zmk_trimode_rf24_available() == rf);
#if LAB_MODE_HOST_GATE
    assert(zmk_endpoint_policy_host_ble_available() == (mode != LAB_MODE_DONGLE));
#endif
}

int main(void) {
    assert(lab_mode_init() == 0);
#if LAB_MODE_HOST_GATE
    assert(test_reconciles == 1);
#else
    assert(test_reconciles == 0);
#endif
#if defined(TEST_RIGHT_BLE)
    expect(LAB_MODE_DONGLE, 0, 1, 1);
    set(LAB_MODE_BLE); expect(LAB_MODE_BLE, 0, 0, 0);
    assert(test_endpoint == 0);
    set(LAB_MODE_DONGLE); expect(LAB_MODE_DONGLE, 0, 1, 1);
    set(LAB_MODE_WIRED); expect(LAB_MODE_WIRED, 1, 1, 0);
    assert(test_saved_mode == LAB_MODE_WIRED);
    uint8_t restored = LAB_MODE_BLE;
    int saves = test_saved_count;
    assert(lab_mode_settings_set("mode", 1, read_mode, &restored) == 0);
    expect(LAB_MODE_BLE, 0, 0, 0);
    assert(test_saved_count == saves);
    set(LAB_MODE_WIRED);
    test_now += CONFIG_ZMK_TRIMODE_SWITCH_GUARD_MS - 1;
    lab_mode_set(LAB_MODE_BLE);
    drain();
    assert(lab_mode_current() == LAB_MODE_WIRED);
    assert(test_saved_mode == LAB_MODE_WIRED);
    test_now += 1;
    lab_mode_set(LAB_MODE_BLE);
    drain();
    expect(LAB_MODE_BLE, 0, 0, 0);
    assert(test_saved_mode == LAB_MODE_BLE);
    cycle(); expect(LAB_MODE_DONGLE, 0, 1, 1);
    cycle(); expect(LAB_MODE_WIRED, 1, 1, 0);
    cycle(); expect(LAB_MODE_BLE, 0, 0, 0);
    assert(test_endpoint == 0);
#elif defined(TEST_LEFT_TRI)
    expect(LAB_MODE_DONGLE, 0, 1, 1);
    set(LAB_MODE_BLE); expect(LAB_MODE_BLE, 1, 0, 0);
    assert(test_endpoint == ZMK_TRANSPORT_BLE);
    cycle(); expect(LAB_MODE_DONGLE, 0, 1, 1);
    cycle(); expect(LAB_MODE_WIRED, 1, 1, 0);
    assert(test_endpoint == ZMK_TRANSPORT_USB);
    cycle(); expect(LAB_MODE_BLE, 1, 0, 0);
    uint8_t restored = LAB_MODE_BLE;
    assert(lab_mode_settings_set("mode", 1, read_mode, &restored) == 0);
    expect(LAB_MODE_BLE, 1, 0, 0);
    int clears = test_clears;
    int reconciles = test_reconciles;
    restored = LAB_MODE_DONGLE;
    assert(lab_mode_settings_set("mode", 1, read_mode, &restored) == 0);
    assert(test_clears == clears + 1);
    assert(test_reconciles == reconciles + 1);
    set(LAB_MODE_WIRED);
    test_role_error = -EALREADY;
    set(LAB_MODE_DONGLE);
    expect(LAB_MODE_WIRED, 1, 1, 0);
    assert(test_saved_mode == LAB_MODE_WIRED);
    test_role_error = 0;
    test_now += CONFIG_ZMK_TRIMODE_SWITCH_GUARD_MS - 1;
    lab_mode_set(LAB_MODE_BLE); drain();
    expect(LAB_MODE_WIRED, 1, 1, 0);
    test_now++;
    lab_mode_set(LAB_MODE_BLE); drain();
    expect(LAB_MODE_BLE, 1, 0, 0);
#elif defined(TEST_LEGACY)
    expect(LAB_MODE_DONGLE, 0, 1, 1);
    set(LAB_MODE_DONGLE);
    cycle(); expect(LAB_MODE_BLE, 0, 0, 0);
    cycle(); expect(LAB_MODE_WIRED, 0, 1, 0);
    cycle(); expect(LAB_MODE_DONGLE, 0, 1, 1);
    uint8_t restored = LAB_MODE_BLE;
    assert(lab_mode_settings_set("mode", 1, read_mode, &restored) == 0);
    expect(LAB_MODE_BLE, 0, 0, 0);
#elif defined(TEST_NO_BLE)
    expect(LAB_MODE_DONGLE, 0, 1, 1);
    set(LAB_MODE_BLE); expect(LAB_MODE_DONGLE, 0, 1, 1);
    assert(test_saved_count == 0);
    cycle(); expect(LAB_MODE_WIRED, 1, 1, 0);
    cycle(); expect(LAB_MODE_DONGLE, 0, 1, 1);
    lab_mode_set(LAB_MODE_BLE); assert(lab_mode_current() == LAB_MODE_DONGLE);
    uint8_t junk = LAB_MODE_BLE;
    assert(lab_mode_settings_set("mode", 1, read_mode, &junk) == 0);
    assert(lab_mode_current() == LAB_MODE_DONGLE);
#endif
#if CONFIG_ZMK_TRIMODE_STANDALONE_HALF
    uint8_t invalid = UINT8_MAX;
    assert(lab_mode_settings_set("mode", 1, read_mode, &invalid) == 0);
    expect(LAB_MODE_DONGLE, 0, 1, 1);
    assert(test_saved_mode == LAB_MODE_DONGLE);
#endif
    set(LAB_MODE_DONGLE);
    int before_stale_request = test_saved_count;
    test_now += 501;
    lab_mode_set_checked(LAB_MODE_WIRED, detent_selected);
    drain();
    assert(lab_mode_current() == LAB_MODE_DONGLE && test_saved_count == before_stale_request);
    lab_mode_set(LAB_MODE_WIRED);
    drain();
    assert(lab_mode_current() == LAB_MODE_WIRED);
    set(LAB_MODE_DONGLE);
    int saved = test_saved_count;
    test_now += 501;
    lab_mode_set(LAB_MODE_WIRED);
    assert(lab_mode_current() == LAB_MODE_DONGLE);
    assert(test_saved_count == saved);
    /* Simulate another caller (including TX) while application is pending. */
    lab_mode_set(LAB_MODE_DONGLE);
    uint8_t busy_restore = LAB_MODE_DONGLE;
    assert(lab_mode_settings_set("mode", 1, read_mode, &busy_restore) == -EBUSY);
    test_reenter = true;
    drain();
    test_reenter = false;
    assert(lab_mode_current() == LAB_MODE_WIRED);
    assert(test_saved_count == saved + 1);
    assert(!mode_work.pending && !atomic_get(&mode_busy));
    test_now += 501;
    test_submit_error = -EIO;
    lab_mode_set(LAB_MODE_DONGLE);
    assert(lab_mode_current() == LAB_MODE_WIRED);
    assert(!atomic_get(&mode_busy));
    test_submit_error = 0;
    lab_mode_set(LAB_MODE_DONGLE); drain();
    assert(lab_mode_current() == LAB_MODE_DONGLE);
#if CONFIG_ZMK_TRIMODE_STANDALONE_HALF
    saved = test_saved_count;
    test_role_error = -EALREADY;
    set(LAB_MODE_WIRED);
    expect(LAB_MODE_DONGLE, 0, 1, 1);
    assert(test_saved_count == saved);
    test_role_error = 0;
#endif
    return 0;
}
