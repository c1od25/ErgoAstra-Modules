/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * Tri-mode state: which link each board uses to reach the host.
 *   DONGLE: halves are RF24 peripherals behind the dongle (A is peripheral role)
 *   BLE:    A is central (BLE HID to host + split BLE to B), B is BLE peripheral
 *   WIRED:  A is central (USB HID to host + wired UART split to B)
 *
 * Applied on every board (dongle treats it as a no-op beyond logging). The
 * invocation is routed by the core GLOBAL-locality forwarding, so a single
 * &mode press on whichever board is central reaches all three boards.
 *
 * DUAL24 single-mode reuse (CONFIG_ZMK_TRIMODE_STANDALONE_HALF, rf_left / rf_right):
 * the same two states double as a wired/wireless toggle with no BLE —
 * DONGLE = wireless half (RF24 peripheral), WIRED = standalone USB keyboard
 * (split central). Without BLE support, cycle/set skip BLE. Each half
 * toggles independently and locally (its own &modelocal key).
 * With CONFIG_ZMK_SPLIT_BLE, both halves cycle DONGLE -> WIRED -> BLE;
 * CONFIG_ZMK_TRIMODE_BLE_CENTRAL selects the BLE central (left only).
 *
 * Tri-mode (CONFIG_ZMK_TRIMODE_HOST_HALF, implies dual-role): the A key
 * cycles DONGLE -> WIRED -> BLE. WIRED/BLE are both split-central; they
 * differ by HID endpoint (USB vs BLE) selected in apply_mode, with BT
 * enabled throughout; host HID is gated off in DONGLE.
 */
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/settings/settings.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(lab_mode, CONFIG_LOG_DEFAULT_LEVEL);

#include <zmk/split/role.h>
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_LEGACY_DUAL_ROLE) || IS_ENABLED(CONFIG_ZMK_TRIMODE_HOST_HALF)
#include <zmk/ble.h>
#define LAB_MODE_HOST_GATE 1
#else
#define LAB_MODE_HOST_GATE 0
#endif
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_HOST_HALF)
#include <zmk/endpoints.h>
#endif

#include <zmk_feature_trimode/mode.h>

/* BLE split peripherals need the BLE mode without the left host endpoint logic. */
#define LAB_MODE_HAS_BLE \
    (IS_ENABLED(CONFIG_ZMK_TRIMODE_HOST_HALF) || IS_ENABLED(CONFIG_ZMK_SPLIT_BLE))

#if IS_ENABLED(CONFIG_ZMK_SPLIT_DUAL_ROLE)
/* Runtime dual-role links both split sides. Role flips are handled by
 * zmk_split_role_set_central(), but WIRED<->BLE keeps the central role, so the
 * role setter short-circuits and the central transport list is never
 * re-evaluated. Force both sides to re-check availability on every mode
 * application so the mode-gated BLE split transport is actually selected. */
extern int zmk_split_central_transport_refresh(void);
extern int zmk_split_peripheral_transport_refresh(void);

static void lab_mode_refresh_transports(void) {
    int rc = zmk_split_central_transport_refresh();
    int peripheral_rc = zmk_split_peripheral_transport_refresh();
    if ((rc < 0 && rc != -ENODEV) || (peripheral_rc < 0 && peripheral_rc != -ENODEV)) {
        LOG_ERR("Mode transport refresh failed (%d, %d)", rc, peripheral_rc);
    }
}
#else
static inline void lab_mode_refresh_transports(void) {}
#endif

static atomic_t current_mode =
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_LEGACY_DUAL_ROLE) || IS_ENABLED(CONFIG_ZMK_TRIMODE_LEGACY_HALF)
    LAB_MODE_WIRED; /* 半区默认有线：直连主机当键盘；按键（Q+W 组合）切回其他模式 */
#else
    LAB_MODE_DONGLE; /* dongle 默认 RF24 central；DUAL24 左半区默认无线（现状行为） */
#endif
static bool mode_loaded;
/* Never wait here: callers can hold the RF24 TX mutex. The worker may need it. */
static atomic_t mode_busy;
static uint8_t pending_mode;
static bool (*pending_check)(uint8_t);
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
static int64_t last_change_ms = -1000;
static int64_t previous_change_ms;
#endif

__weak void lab_rf24_transport_notify_mode(void) {}

__weak void lab_rf24_central_notify_mode_real(uint8_t mode) { ARG_UNUSED(mode); }

#if IS_ENABLED(CONFIG_ZMK_TRIMODE_EXTERNAL_MODE_LEDS)
__weak void lab_mode_applied(uint8_t mode) { ARG_UNUSED(mode); }
#endif

#if IS_ENABLED(CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT)
#include <layer_mode.h>
#endif

static int apply_mode(uint8_t mode)
{
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_LEGACY_DUAL_ROLE) || IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    uint8_t previous_mode = lab_mode_current();
#endif
#if LAB_MODE_HOST_GATE
    if (mode == LAB_MODE_DONGLE && zmk_endpoint_policy_host_ble_available() &&
        zmk_split_role_is_central()) {
        /* Reuse the role setter's all-up while the old HID gate is still open. */
        int err = zmk_split_role_set_central(false);
        if (err) {
            LOG_ERR("Pre-close role change failed (%d)", err);
            if (zmk_split_role_is_central()) {
                return err;
            }
        }
    }
#endif
#if IS_ENABLED(CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT)
    if (mode != LAB_MODE_WIRED) {
        ls_wired_mode(false);
    }
#endif
    atomic_set(&current_mode, mode);
#if LAB_MODE_HOST_GATE
    zmk_ble_reconcile_host_mode();
#endif

#if IS_ENABLED(CONFIG_ZMK_TRIMODE_LEGACY_DUAL_ROLE) || IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    bool central = mode == LAB_MODE_WIRED ||
                   (mode == LAB_MODE_BLE && IS_ENABLED(CONFIG_ZMK_TRIMODE_BLE_CENTRAL));
    int err = zmk_split_role_set_central(central);
    if (err) {
        LOG_ERR("Mode role change failed (%d)", err);
        if (zmk_split_role_is_central() != central) {
            atomic_set(&current_mode, previous_mode);
#if LAB_MODE_HOST_GATE
            zmk_ble_reconcile_host_mode();
#endif
            lab_mode_refresh_transports();
#if IS_ENABLED(CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT)
            ls_wired_mode(previous_mode == LAB_MODE_WIRED);
#endif
            return err;
        }
    }
    lab_mode_refresh_transports();
#endif

/* The controller stays enabled for split BLE; host reconciliation is asynchronous. */

#if IS_ENABLED(CONFIG_ZMK_TRIMODE_HOST_HALF)
    /* Local modes differ by HID endpoint only (the preference is persisted
     * by the endpoint stack itself). */
    if (mode == LAB_MODE_BLE) {
        zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_BLE);
    } else if (mode == LAB_MODE_WIRED) {
        zmk_endpoint_set_preferred_transport(ZMK_TRANSPORT_USB);
    }
#endif

#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF) && !IS_ENABLED(CONFIG_ZMK_TRIMODE_EXTERNAL_MODE_LEDS)
    /* LEDs follow every mode application (key, boot default, settings load),
     * so they are always the ground truth of the effective mode. */
    lab_mode_leds_set(mode);
#endif

    lab_rf24_transport_notify_mode();
#if IS_ENABLED(CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT)
    ls_wired_mode(mode == LAB_MODE_WIRED);
#endif
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_EXTERNAL_MODE_LEDS)
    lab_mode_applied(mode);
#endif
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_LEGACY_DONGLE)
    lab_rf24_central_notify_mode_real(mode);
#endif
    LOG_INF("mode -> %u", mode);
    return mode;
}

static bool persist_request;
static void mode_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    if (pending_check && !pending_check(pending_mode)) {
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
        /* An obsolete request never switched mode and must not delay the final detent. */
        last_change_ms = previous_change_ms;
#endif
        atomic_clear(&mode_busy);
        return;
    }
    int applied = apply_mode(pending_mode);
    if (applied >= 0 && persist_request) {
        uint8_t mode = applied;
        int err = settings_save_one("lab/mode", &mode, sizeof(mode));
        if (err) {
            LOG_ERR("Mode save failed (%d)", err);
        }
    }
    atomic_clear(&mode_busy);
}

K_WORK_DEFINE(mode_work, mode_work_handler);

static void request_mode(uint8_t mode, bool (*still_selected)(uint8_t), bool persist)
{
    if (mode > LAB_MODE_WIRED) {
        return;
    }
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF) && !LAB_MODE_HAS_BLE
    /* Dual-only builds have no BLE: refuse the dead state (no transport, no
     * HID), fail-closed. Tri-mode builds allow BLE. */
    if (mode == LAB_MODE_BLE) {
        return;
    }
#endif
    if (!atomic_cas(&mode_busy, 0, 1)) {
        return;
    }
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    /* Key behavior and transport interception can deliver the same physical
     * press twice. Consumers with hardware selectors may shorten this guard. */
    int64_t now = k_uptime_get();
    if (now - last_change_ms < CONFIG_ZMK_TRIMODE_SWITCH_GUARD_MS) {
        atomic_clear(&mode_busy);
        return;
    }
    previous_change_ms = last_change_ms;
    last_change_ms = now;
#endif
    pending_mode = mode;
    persist_request = persist;
    pending_check = still_selected;
    int err = k_work_submit(&mode_work);
    if (err < 0) {
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
        last_change_ms = previous_change_ms;
#endif
        atomic_clear(&mode_busy);
        LOG_ERR("Mode work submission failed (%d)", err);
    }
}

void lab_mode_set_checked(uint8_t mode, bool (*still_selected)(uint8_t)) {
    request_mode(mode, still_selected, true);
}


void lab_mode_set(uint8_t mode) { lab_mode_set_checked(mode, NULL); }

void lab_mode_cycle(void)
{
    uint8_t mode = lab_mode_current();
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF) && LAB_MODE_HAS_BLE
    /* 三态循环：DONGLE(2.4G) -> WIRED(USB) -> BLE -> DONGLE。
     * 显式顺序（不用枚举取模：枚举是 DONGLE=0/BLE=1/WIRED=2，取模会走错序）。 */
    uint8_t next = (mode == LAB_MODE_DONGLE)   ? LAB_MODE_WIRED
                   : (mode == LAB_MODE_WIRED) ? LAB_MODE_BLE
                                                      : LAB_MODE_DONGLE;
    lab_mode_set(next);
#elif IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    /* 双态拨动：DONGLE(无线) <-> WIRED(有线)，跳过无用的 BLE。 */
    lab_mode_set(mode == LAB_MODE_DONGLE ? LAB_MODE_WIRED : LAB_MODE_DONGLE);
#else
    uint8_t next = (mode + 1) % (LAB_MODE_WIRED + 1);
    lab_mode_set(next);
#endif
}

uint8_t lab_mode_current(void) { return atomic_get(&current_mode); }

#if LAB_MODE_HOST_GATE
bool zmk_endpoint_policy_host_ble_available(void) { return lab_mode_current() != LAB_MODE_DONGLE; }
bool zmk_endpoint_policy_usb_available(void) { return lab_mode_current() == LAB_MODE_WIRED; }
bool zmk_endpoint_policy_ble_available(void) { return lab_mode_current() == LAB_MODE_BLE; }
#endif

bool zmk_trimode_rf24_available(void) { return lab_mode_current() == LAB_MODE_DONGLE; }

bool zmk_split_wired_transport_available(void) {
    return lab_mode_current() != LAB_MODE_BLE;
}

/* BLE split (central or peripheral) only exists in BLE mode. Without this gate
 * the fork's BLE transports report "available" in every mode (they only check
 * settings_loaded), so a WIRED half could still latch the BLE split link. */
bool zmk_split_bt_transport_available(void) { return lab_mode_current() == LAB_MODE_BLE; }

static int lab_mode_settings_set(const char *name, size_t len, settings_read_cb read_cb,
                                 void *cb_arg)
{
    const char *next;
    if (!settings_name_steq(name, "mode", &next) || next) {
        return -ENOENT;
    }
    if (len != sizeof(uint8_t)) {
        return -EINVAL;
    }

    uint8_t mode;
    int rc = read_cb(cb_arg, &mode, sizeof(mode));
    if (rc <= 0) {
        return -EINVAL;
    }

    uint8_t requested_mode = mode;
#if IS_ENABLED(CONFIG_ZMK_TRIMODE_STANDALONE_HALF)
    /* Settings bypass lab_mode_set: reject invalid or unsupported modes here too. */
    if (mode > LAB_MODE_WIRED || (!LAB_MODE_HAS_BLE && mode == LAB_MODE_BLE)) {
        mode = LAB_MODE_DONGLE;
    }
#endif

    if (!atomic_cas(&mode_busy, 0, 1)) {
        return -EBUSY;
    }
    int applied = apply_mode(mode);
    if (applied < 0) {
        atomic_clear(&mode_busy);
        return applied;
    }
    mode_loaded = true;
    mode = applied;
    int err = 0;
    if (mode != requested_mode) {
        err = settings_save_one("lab/mode", &mode, sizeof(mode));
    }
    atomic_clear(&mode_busy);
    return err;
}

SETTINGS_STATIC_HANDLER_DEFINE(lab_mode, "lab", NULL, lab_mode_settings_set, NULL, NULL);

/* boot 时若无已存模式设置，应用默认模式（DONGLE 板=RF24 central；半区=WIRED）。
 * 注意在 split central/peripheral SYS_INIT 之后运行，靠 role_set_central 的
 * transport refresh 机制完成角色切换。 */
static int lab_mode_init(void)
{
    if (!atomic_cas(&mode_busy, 0, 1)) {
        return -EBUSY;
    }
    int applied = 0;
    if (!mode_loaded) {
        applied = apply_mode(lab_mode_current());
    }
    atomic_clear(&mode_busy);
    return applied < 0 ? applied : 0;
}

SYS_INIT(lab_mode_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
