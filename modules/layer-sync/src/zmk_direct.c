/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zmk/keymap.h>
#include "layer_session.h"
#include "layer_mixed.h"
#if CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT
#include <zmk/usb.h>
#include <zmk_feature_trimode/mode.h>
#include "layer_direct.h"
#include "layer_mode.h"
#endif
#if IS_ENABLED(CONFIG_ERGOASTRA_EAP4)
#include <eap4_root.h>
#endif

BUILD_ASSERT(ZMK_KEYMAP_LAYERS_LEN <= 32);
#if CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT
static struct ls_direct direct;
static struct ls_state *const state = &direct.channel.state;
static bool wired;
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
static bool mixed;
#endif
#else
static struct ls_channel hub;
static struct ls_state *const state = &hub.state;
static const bool wired = true;
#endif
static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(wake, 0, 1);
static uint32_t applied, locked;

/* Only touch transitions owned by mo/tog. Drop a lock before restoring an
 * overlapping momentary hold. The keymap API does not invoke behaviors. */
static void apply_layers(void) {
    uint32_t next = ls_layers(state);
    uint32_t changed = (applied ^ next) | (locked ^ state->toggled);
    applied = next;
    locked = state->toggled;
    while (changed) {
        unsigned layer = __builtin_ctz(changed);
        changed &= changed - 1;
        if (layer >= ZMK_KEYMAP_LAYERS_LEN || layer == zmk_keymap_layer_default()) {
            continue;
        }
        if (!(locked & BIT(layer)) && zmk_keymap_layer_locked(layer)) {
            zmk_keymap_layer_deactivate(layer, true);
        }
        if (next & BIT(layer)) {
            zmk_keymap_layer_activate(layer, (locked & BIT(layer)) != 0);
        } else {
            zmk_keymap_layer_deactivate(layer, false);
        }
    }
}

#if !(CONFIG_LAB_RF24_EAP4_INPUT && CONFIG_ERGOASTRA_EAP4_UNIFIED && CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT)
static void apply_remote(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&lock, K_FOREVER);
    apply_layers();
    k_mutex_unlock(&lock);
}
static K_WORK_DEFINE(remote, apply_remote);
#endif

bool zmk_behavior_layer_hold(uint32_t position, uint32_t layer, bool pressed, bool locking) {
    if (locking || position >= LS_POSITIONS || layer >= ZMK_KEYMAP_LAYERS_LEN) {
        return false;
    }
    k_mutex_lock(&lock, K_FOREVER);
    bool handled = wired && (pressed || state->positions[position]);
    if (handled && ls_hold(state, position, layer, pressed)) {
        apply_layers();
        k_sem_give(&wake);
    }
    k_mutex_unlock(&lock);
    return handled;
}

bool zmk_behavior_layer_flip(uint32_t position, uint32_t layer, bool locking) {
    if (!locking || position >= LS_POSITIONS || layer >= ZMK_KEYMAP_LAYERS_LEN ||
        layer == zmk_keymap_layer_default()) {
        return false;
    }
    k_mutex_lock(&lock, K_FOREVER);
    bool handled = wired && ls_toggle(state, layer);
    if (handled) {
        apply_layers();
        k_sem_give(&wake);
    }
    k_mutex_unlock(&lock);
    return handled;
}

#if CONFIG_ERGOASTRA_LAYER_SYNC_DIRECT
static void stop_link(void) {
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
    if (mixed) {
        ls_mixed_radio_stop();
        ls_stop(&direct.channel);
        mixed = false;
        return;
    }
#endif
    ls_direct_stop(&direct);
}

void ls_wired_mode(bool enabled) {
    k_mutex_lock(&lock, K_FOREVER);
    if (wired != enabled) {
        wired = enabled;
        if (!enabled) {
            stop_link();
            memset(state->positions, 0, sizeof(state->positions));
            state->held = 0;
            apply_layers();
        } else {
            locked = state->toggled = zmk_keymap_layer_locks();
            applied = locked;
        }
        k_sem_give(&wake);
    }
    k_mutex_unlock(&lock);
}

static bool ready(void) {
    return wired && lab_mode_current() == LAB_MODE_WIRED && zmk_usb_is_hid_ready();
}

/* The same lock serializes the entire claim with trimode's pre-switch revoke. */
static int claim(void) { return ready() ? 0 : -EBUSY; }
static void release(void) {}
static void notify(const struct esb_evt *event) {
    if (event->evt_id == ESB_EVENT_RX_RECEIVED) {
        k_sem_give(&wake);
    }
}
static const struct ls_radio_owner owner = {claim, release, notify};

static void direct_worker(void *a, void *b, void *c) {
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    const enum ls_product product = IS_ENABLED(CONFIG_ERGOASTRA_LAYER_SYNC_AIR) ? LS_EAAIR : LS_EA3;
    const enum ls_node self = CONFIG_LAB_RF24_PERIPHERAL_ID ? LS_RIGHT : LS_LEFT;
#if IS_ENABLED(CONFIG_ERGOASTRA_EAP4)
    const char *hex = EAP4_ROOT_HEX;
#else
    const char *hex = CONFIG_LAB_RF24_AES_KEY_HEX;
#endif
    uint8_t key[16];
    if (strlen(hex) != 32 || hex2bin(hex, 32, key, sizeof(key)) != sizeof(key)) {
        return;
    }
    uint32_t last_poll = 0;
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
    bool try_hub = false;
#endif
    for (;;) {
        k_mutex_lock(&lock, K_FOREVER);
        k_timeout_t wait = wired ? K_MSEC(25) : K_FOREVER;
        if (!ready()) {
            stop_link();
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
            try_hub = false;
#endif
        } else {
            uint32_t now = k_uptime_get_32();
            int rc = 0;
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
            if (try_hub) {
                if (!mixed) {
                    struct ls_route route = {LS_MIXED, LS_DONGLE, self};
                    rc = ls_start(&direct.channel, product, route, self, key, now, 180);
                    if (!rc) {
                        rc = ls_mixed_radio_start();
                        mixed = !rc;
                    }
                }
                if (!rc && !ls_tick(&direct.channel, now)) {
                    uint8_t frame[32], ack[32];
                    if (!ls_send(&direct.channel, frame) &&
                        !ls_mixed_radio_poll(frame, ack)) {
                        ls_accept(&direct.channel, ack, sizeof(ack), k_uptime_get_32());
                    }
                    wait = K_MSEC(1);
                } else {
                    stop_link();
                    try_hub = false;
                    wait = K_MSEC(1);
                }
            } else {
#endif
            if (!direct.owner) {
                rc = ls_direct_start(&direct, &owner, product, self, key,
                                     CONFIG_LAB_RF24_CHANNEL, now, 250);
            }
            if (!rc) {
                bool due = now != last_poll;
                rc = ls_direct_step(&direct, now, due);
                if (due) {
                    last_poll = now;
                }
            }
            if (rc && rc != -ENOMEM && rc != -EBUSY) {
                ls_direct_stop(&direct);
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
                try_hub = true;
#endif
            }
            if (direct.owner) {
                /* A coalesced RX notification must not leave a pending ACK
                 * behind for ten follower polls. Only the follower transmits. */
                wait = K_MSEC(1);
            }
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
            }
#endif
        }
        if (applied != ls_layers(state) || locked != state->toggled) {
#if CONFIG_LAB_RF24_EAP4_INPUT && CONFIG_ERGOASTRA_EAP4_UNIFIED
            /* EA3: apply the accepted snapshot before the next poll can
             * replace it. This is the dedicated thread, never an ESB ISR. */
            apply_layers();
#else
            k_work_submit(&remote);
#endif
        }
        k_mutex_unlock(&lock);
        k_sem_take(&wake, wait);
    }
}

K_THREAD_DEFINE(ls_worker, 4096, direct_worker, NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, 0);
#else
/* Receiver: never forward ordinary keys to the wired half. Both HID paths
 * resolve their own bindings against the shared layer state. */
static uint32_t seen[2];
static bool online[2];
static uint8_t follower;

static bool eligible(uint8_t side, uint32_t now) {
    for (unsigned i = 0; i < 2; i++) {
        if (now - seen[i] >= CONFIG_LAB_RF24_SEEN_WINDOW_MS) {
            online[i] = false;
        }
    }
    return !online[side] && online[side ^ 1];
}

static void expire_hub(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(expiry, expire_hub);
static void expire_hub(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&lock, K_FOREVER);
    uint32_t now = k_uptime_get_32();
    if (hub.phase != LS_STOPPED) {
        if (!eligible(follower, now) || ls_tick(&hub, now)) {
            ls_stop(&hub);
            apply_layers();
        } else {
            k_work_reschedule(&expiry, K_MSEC(20));
        }
    }
    k_mutex_unlock(&lock);
}

void ls_input_seen(uint8_t side, uint32_t now) {
    k_mutex_lock(&lock, K_FOREVER);
    online[side] = true;
    seen[side] = now;
    if (hub.phase != LS_STOPPED && follower == side) {
        ls_stop(&hub);
        k_work_submit(&remote);
    }
    k_mutex_unlock(&lock);
}

int ls_hub_exchange(uint8_t side, const uint8_t frame[32], uint8_t ack[32], uint32_t now) {
    if (side > 1 || k_mutex_lock(&lock, K_NO_WAIT)) {
        return -EBUSY;
    }
    int rc = -ENOTCONN;
    if (!eligible(side, now)) {
        goto out;
    }
    if (hub.phase != LS_STOPPED && (follower != side || ls_tick(&hub, now))) {
        ls_stop(&hub);
        k_work_submit(&remote);
    }
    if (hub.phase == LS_STOPPED) {
        uint8_t key[16];
        if (frame[0] != 0x40 || hex2bin(EAP4_ROOT_HEX, 32, key, sizeof(key)) != sizeof(key)) {
            goto out;
        }
        follower = side;
        struct ls_route route = {LS_MIXED, LS_DONGLE, side};
        rc = ls_start(&hub, IS_ENABLED(CONFIG_LAB_RF24_EAP4_INPUT) ? LS_EA3 : LS_EAAIR,
                      route, LS_DONGLE, key, now, 180);
        if (rc) {
            goto out;
        }
        k_work_reschedule(&expiry, K_MSEC(20));
    }
    rc = ls_accept(&hub, frame, 32, now);
    if (!rc) {
        rc = ls_send(&hub, ack);
        if (applied != ls_layers(state) || locked != state->toggled) {
            k_work_submit(&remote);
        }
    }
out:
    k_mutex_unlock(&lock);
    return rc;
}
#endif
