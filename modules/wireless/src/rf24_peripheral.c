/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <string.h>
#include <errno.h>

LOG_MODULE_REGISTER(lab_rf24_periph, CONFIG_LOG_DEFAULT_LEVEL);

#include <zmk/split/transport/peripheral.h>

#include "rf24_packet.h"
#include "positions.h"

#include <studio_behaviors/outputs.h>
#include "rf24_keymap_sync_codec.h"
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
#include "rf24_keymap_sync.h"
#endif
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
#include "rf24_wireless_settings.h"
#endif
#include "rf24_radio.h"

#include <zmk_feature_trimode/mode.h>
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
#include <zmk/battery.h>
#endif
#if CONFIG_LAB_RF24_CRYPTO
#include "rf24_crypto.h"
#endif

#include "session.h"
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
#define TX_THREAD_STACK 4096
#else
#define TX_THREAD_STACK 1024
#endif

enum tx_kind { TX_KEY, TX_BATTERY, TX_KEEPALIVE };

struct tx_item {
    enum tx_kind kind;
    uint8_t position;
    uint8_t data;
    uint8_t output_query;
};

/* Split queues: keys own a deep reserved lane, telemetry shares a shallow
 * one. A key can never be evicted by a heartbeat; a dropped key is healed
 * by the next heartbeat snapshot (absolute bitmap), so drops stay bounded. */
K_MSGQ_DEFINE(key_msgq, sizeof(struct tx_item), 32, 4);
K_MSGQ_DEFINE(tele_msgq, sizeof(struct tx_item), 8, 4);

bool wireless_keys_pending(void) { return k_msgq_num_used_get(&key_msgq) != 0; }

static bool enabled;
/* ZMK activity idle flag (lab_idle.c). Guarded by state_lock; only the tx
 * thread reads it, to choose the heartbeat interval. */
static bool idle_mode;
static uint8_t seq;
/* Local pressed bitmap, bit i = key position i held (48 local positions). */
static uint64_t pressed_bitmap;
static uint64_t sent_bitmap;
/* TX may wait for ACKs; producers only take the short queue/state lock. */
K_MUTEX_DEFINE(tx_mutex);
static struct k_spinlock state_lock;
/* Battery is latest-value-only: never queued, overwrites in place. */
static uint8_t latest_batt_level;
static bool batt_pending;

#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
/* Last time the periodic battery replay was flagged (k_uptime_get() ms). */
static int64_t last_batt_replay_ms;

/* Flag the last known battery level for (re)transmission. Only sets a flag
 * under the short state spinlock; the actual send happens later in tx_loop.
 * Deliberately never called from the key/mode path, so a mode switch is never
 * blocked by battery traffic (the half must always stay switchable). */
static void battery_replay_flag(void) {
    k_spinlock_key_t key = k_spin_lock(&state_lock);
    batt_pending = true;
    k_spin_unlock(&state_lock, key);
}

#endif
static uint32_t key_drop_count;
static uint32_t tele_drop_count;
static uint32_t key_count;
static zmk_split_transport_peripheral_status_changed_cb_t status_cb;

/* Wakes tx_loop when the mode changes so it starts/stops RF activity promptly
 * instead of waiting out the heartbeat interval. */
static K_SEM_DEFINE(tx_wake_sem, 0, 1);

extern struct zmk_split_transport_peripheral lab_rf24_peripheral;

K_THREAD_STACK_DEFINE(tx_stack, TX_THREAD_STACK);
static struct k_thread tx_thread;

static struct zmk_split_transport_status lab_rf24_periph_get_status(void) {
    return (struct zmk_split_transport_status){
        .available = zmk_trimode_rf24_available(),
        .enabled = enabled,
        .connections = enabled ? ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_ALL_CONNECTED
                               : ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_DISCONNECTED,
    };
}

static void send_packet(uint8_t kind, uint8_t data, uint64_t value) {
    const uint8_t side = CONFIG_LAB_RF24_PERIPHERAL_ID;
    bool query = kind < RF24_SNAP_POS_MAX;
    if (query || kind == RF24_POS_KEEPALIVE) {
        (void)wireless_send_keys(query ? sent_bitmap : value, !query && (data & RF24_HB_IDLE));
        if (!query || !data || !value) {
            return;
        }
    }
    uint8_t message[12] = {side, seq++, kind, data};
    uint8_t wire[RF24_CRYPT_AIR_LEN], response[RF24_CRYPT_AIR_LEN];
    if (query) {
        rf24_sync_packet(message, side, ZSB_SYNC_OUTPUT, kind);
    }
    int rc = lab_rf24_crypto_encrypt(message, wire);
    if (!rc) {
        rc = lab_nrf24_send(wire, sizeof(wire));
    }
    if (!query) {
        return;
    }
    if (rc) {
        if (value != ZSB_QUERY_ONLY) {
            zsb_apply_output((uint8_t)value & ~ZSB_GLOBAL);
        }
    } else if (lab_nrf24_sync_listen(side, response, sizeof(response), false) == sizeof(response) &&
               !lab_rf24_crypto_decrypt_reply(response, message)) {
        zsb_apply_output(zsb_reply_selection(message, wire, side));
    }
}
static void heartbeat_tick(void) {
    /* Only include queued transitions once they reach the head of the stream. */
    k_spinlock_key_t key = k_spin_lock(&state_lock);
    if (k_msgq_num_used_get(&key_msgq) == 0) {
        sent_bitmap = pressed_bitmap;
    }
    /* Shallow-sleep marker for the dongle display: only when genuinely idle
     * (activity idle AND nothing held). A held key keeps the normal interval
     * and must not claim asleep, or the screen would go blue with keys down. */
    bool idle = idle_mode && pressed_bitmap == 0;
    k_spin_unlock(&state_lock, key);
    send_packet(RF24_POS_KEEPALIVE, RF24_SNAP_MAGIC | (idle ? RF24_HB_IDLE : 0), sent_bitmap);
}

static int64_t tx_wait_ms(int64_t now, int64_t last_hb_ms, uint32_t hb_interval) {
    int64_t wait_ms = (int64_t)hb_interval - (now - last_hb_ms);
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
    /* Battery replay has its own deadline, including during slow idle
     * heartbeats. Waking for battery must not force a heartbeat packet. */
    int64_t battery_wait_ms = CONFIG_LAB_RF24_BATT_REPLAY_MS - (now - last_batt_replay_ms);
    if (battery_wait_ms < wait_ms) {
        wait_ms = battery_wait_ms;
    }
#endif
    return wait_ms < 1 ? 1 : wait_ms;
}

#if CONFIG_LAB_RF24_NATIVE_ESB
void radio_tx_progress(void);
#else
static inline void radio_tx_progress(void) {}
#endif

static void tx_loop(void *a, void *b, void *c) {
    struct tx_item item;
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    int64_t last_hb_ms = 0;
    int64_t quiet_after = 0;
    bool was_idle = false;
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
    int64_t last_key_ticks = -(int64_t)k_ms_to_ticks_ceil64(8);
#endif
    while (true) {
        radio_tx_progress();
        k_mutex_lock(&tx_mutex, K_FOREVER);
        /* Only the DONGLE mode owns the radio. In BLE/WIRED the transport is
         * disabled: park here (the keepalive timer is already stopped, but this
         * thread is permanent) so no heartbeat/keys are put on 2.4G while the
         * half is speaking BLE or USB. */
        if (!enabled || !zmk_trimode_rf24_available()) {
            k_mutex_unlock(&tx_mutex);
            k_sem_take(&tx_wake_sem, K_MSEC(CONFIG_LAB_RF24_KEEPALIVE_MS));
            last_hb_ms = k_uptime_get();
            continue;
        }
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
        int64_t key_interval_ticks = k_ms_to_ticks_ceil64(lab_rf24_wireless_key_interval_ms());
        if (k_uptime_get() >= quiet_after && !wireless_keys_pending() && !wireless_connecting()) {
            lab_rf24_wireless_tx_step();
        }
#endif
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
        if (k_uptime_get() >= quiet_after && !wireless_keys_pending() && !wireless_connecting()) {
            lab_rf24_sync_tx_step();
        }
#endif
        /* Bounded key bias (CONFIG_LAB_RF24_KEYS_PER_HEARTBEAT, default 4):
         * telemetry always gets a slot. A key flood must never starve
         * heartbeats/snapshots — losses peak exactly when keys flow fastest,
         * which is when healing is needed most. */
        for (int n = 0; n < CONFIG_LAB_RF24_KEYS_PER_HEARTBEAT; n++) {
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
            int64_t now_ticks = k_uptime_ticks();
            if (key_interval_ticks && now_ticks - last_key_ticks < key_interval_ticks) {
                break;
            }
#endif
            k_spinlock_key_t key = k_spin_lock(&state_lock);
            int rc = k_msgq_get(&key_msgq, &item, K_NO_WAIT);
            k_spin_unlock(&state_lock, key);
            if (rc != 0) {
                break;
            }
            if (item.kind == TX_KEY) {
                uint8_t payload = item.output_query;
                if (item.position < RF24_SNAP_POS_MAX) {
                    if (item.data) {
                        sent_bitmap |= BIT64(item.position);
                    } else {
                        sent_bitmap &= ~BIT64(item.position);
                    }
                }
                send_packet(item.position, item.data, payload);
                quiet_after = k_uptime_get() + 60;
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
                last_key_ticks = now_ticks;
#endif
            }
        }
        int64_t now = k_uptime_get();
        /* Periodic battery replay: the central's cache is RAM-only and the
         * level is change-gated, so replay the last known value so a rebooted
         * dongle recovers. One extra packet per interval; flag only, no send
         * from here. */
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
        if ((now - last_batt_replay_ms) >= (int64_t)CONFIG_LAB_RF24_BATT_REPLAY_MS) {
            last_batt_replay_ms = now;
            battery_replay_flag();
        }
#endif
        /* Latest battery wins; never queued, never blocks keys. When idle
         * it piggybacks within one heartbeat interval — plenty for a level. */
        k_spinlock_key_t key = k_spin_lock(&state_lock);
        bool send_battery = batt_pending;
        uint8_t battery = latest_batt_level;
        batt_pending = false;
        k_spin_unlock(&state_lock, key);
        if (send_battery) {
            send_packet(RF24_POS_BATTERY, battery, 0);
            k_mutex_unlock(&tx_mutex);
            continue;
        }
        /* Idle policy (lab_idle.c): while ZMK activity is IDLE and no key is
         * held or queued, stretch the heartbeat so we stop poking the air
         * every KEEPALIVE_MS. Presence stays alive because the idle interval
         * stays below the central's SEEN_WINDOW_MS. A held key or a queued
         * event always forces the normal interval — otherwise the central's
         * presence timeout would emit a spurious release. */
        k_spinlock_key_t ikey = k_spin_lock(&state_lock);
        bool idle_pause = idle_mode && pressed_bitmap == 0 && k_msgq_num_used_get(&key_msgq) == 0;
        k_spin_unlock(&state_lock, ikey);
        uint32_t hb_interval =
            idle_pause ? CONFIG_LAB_RF24_IDLE_KEEPALIVE_MS : CONFIG_LAB_RF24_KEEPALIVE_MS;
        /* Fast trailing snapshots cover the final release even if ACKed
         * into a full software queue. Keep refreshing long holds. */
        if (now < quiet_after) {
            hb_interval = 16 + CONFIG_LAB_RF24_PERIPHERAL_ID;
        } else if (sent_bitmap) {
            hb_interval = 40 + CONFIG_LAB_RF24_PERIPHERAL_ID;
        }
        bool tele_due = k_msgq_num_used_get(&tele_msgq) > 0;
        if (wireless_connecting()) {
            hb_interval = 4 + CONFIG_LAB_RF24_PERIPHERAL_ID;
        } else if (idle_pause && wireless_feedback_due(now)) {
            /* A missing ACK must not cost another full idle interval. */
            hb_interval = CONFIG_LAB_RF24_KEEPALIVE_MS;
        }
        if (idle_pause) {
            /* Coalesced telemetry ticks must not accelerate the idle heartbeat. */
            while (k_msgq_get(&tele_msgq, &item, K_NO_WAIT) == 0) {
            }
            tele_due = false;
        }
        /* Advertise entry before stretching the interval. If this packet is
         * lost the next one still fits inside the active presence window. */
        bool entering_idle = idle_pause && !was_idle;
        was_idle = idle_pause;
        /* Heartbeat due: timer tick pending, or interval elapsed (the timer
         * put itself was dropped). Synthesize rather than skip — a missing
         * snapshot is how stuck keys stop healing. */
        if (entering_idle || tele_due || now - last_hb_ms >= hb_interval) {
            /* Coalesce stale heartbeats: only the latest bitmap matters. */
            while (k_msgq_get(&tele_msgq, &item, K_NO_WAIT) == 0) {
            }
            heartbeat_tick();
            last_hb_ms = k_uptime_get();
            k_mutex_unlock(&tx_mutex);
            continue;
        }
        /* Sleep until a key, heartbeat, or battery replay is due. */
        int64_t wait_ms = tx_wait_ms(now, last_hb_ms, hb_interval);
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC) || IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
        wait_ms = MIN(wait_ms, 20);
#endif
        bool keys_pending = k_msgq_num_used_get(&key_msgq) > 0;
        k_timeout_t timeout = K_MSEC(wait_ms);
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
        if (keys_pending && key_interval_ticks) {
            int64_t key_wait_ticks = last_key_ticks + key_interval_ticks - k_uptime_ticks();
            if (key_wait_ticks > 0) {
                timeout = K_TICKS(MIN(k_ms_to_ticks_ceil64(wait_ms), (uint64_t)key_wait_ticks));
                keys_pending = false;
            }
        }
#endif
        k_mutex_unlock(&tx_mutex);
        if (!keys_pending) {
            k_sem_take(&tx_wake_sem, timeout);
        }
    }
}

static void keepalive_expired(struct k_timer *timer) {
    ARG_UNUSED(timer);
    struct tx_item item = {.kind = TX_KEEPALIVE};
    if (k_msgq_put(&tele_msgq, &item, K_NO_WAIT) != 0) {
        tele_drop_count++;
    }
}

K_TIMER_DEFINE(keepalive_timer, keepalive_expired, NULL);

void lab_rf24_peripheral_set_idle(bool idle) {
    /* Called from the activity listener (system workqueue). Only flips the
     * flag and wakes the tx thread, which decides the effective interval and
     * keeps the held-key/queued-event override. */
    k_spinlock_key_t key = k_spin_lock(&state_lock);
    if (idle_mode == idle) {
        k_spin_unlock(&state_lock, key);
        return;
    }
    idle_mode = idle;
    k_spin_unlock(&state_lock, key);
#if IS_ENABLED(CONFIG_LAB_RF24_DYNAMIC_KEEPALIVE_TIMER)
    /* Match the timer to the effective heartbeat so idle mode does not
     * enqueue discarded ticks. Key and mode events still wake the TX thread
     * immediately through tx_wake_sem. */
    uint32_t interval = idle ? CONFIG_LAB_RF24_IDLE_KEEPALIVE_MS : CONFIG_LAB_RF24_KEEPALIVE_MS;
    if (enabled) {
        k_timer_start(&keepalive_timer, K_MSEC(interval), K_MSEC(interval));
    }
#endif
    k_sem_give(&tx_wake_sem);
}

static int lab_rf24_periph_report_event(const struct zmk_split_transport_peripheral_event *event) {
    struct tx_item item = {0};
    k_spinlock_key_t key;
    switch (event->type) {
    case ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_KEY_POSITION_EVENT:
#if CONFIG_ZMK_TRIMODE_STANDALONE_HALF
        /* Dedicated mode key (keymap pos 4, the "A" key): advance the cycle
         * here as well as in the local &modelocal behavior — whichever
         * delivery runs, the configured guard in lab_mode_set collapses the pair
         * into one step (without it the two ms-apart steps cancel out).
         * Never queued/encrypted/on air, so the receiver never types it
         * and the peer may stay powered off. */
        if (event->data.key_position_event.position == CONFIG_LAB_RF24_TOGGLE_POS) {
            if (event->data.key_position_event.pressed) {
                lab_mode_cycle();
            }
            return 0;
        }
#endif
        if (event->data.key_position_event.pressed) {
            item.output_query = zsb_output_query(event->data.key_position_event.position);
        }
        key = k_spin_lock(&state_lock);
        if (!enabled) {
            k_spin_unlock(&state_lock, key);
            return -ENODEV;
        }
        item.kind = TX_KEY;
        int position = air_position(CONFIG_LAB_RF24_PERIPHERAL_ID,
                                    event->data.key_position_event.position, false);
        if (position < 0 || position >= RF24_SNAP_POS_MAX) {
            k_spin_unlock(&state_lock, key);
            return -EINVAL;
        }
        item.position = position;
        item.data = event->data.key_position_event.pressed;
        key_count++;
        if (item.position < RF24_SNAP_POS_MAX) {
            if (item.data) {
                pressed_bitmap |= (UINT64_C(1) << item.position);
            } else {
                pressed_bitmap &= ~(UINT64_C(1) << item.position);
            }
        }
        if (k_msgq_put(&key_msgq, &item, K_NO_WAIT) != 0) {
            /* Dropped here, healed by the next snapshot: the bitmap above
             * already holds the truth. */
            key_drop_count++;
        }
        k_spin_unlock(&state_lock, key);
        k_sem_give(&tx_wake_sem);
        lab_nrf24_sync_wake_radio();
        return 0;
#if CONFIG_LAB_RF24_NATIVE_ESB
    case ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_SENSOR_EVENT: {
        /* EC11: 80 pulses per revolution, 4.5 degrees per pulse. */
        struct sensor_value v = event->data.sensor_event.channel_data.value;
        int pulses = (v.val1 * 2 + v.val2 / 500000) / 9;
        if (!pulses || pulses < -127 || pulses > 127) {
            return -EINVAL;
        }
        item = (struct tx_item){.kind = TX_KEY, .position = RF24_EC11_KIND,
                                .data = (uint8_t)(int8_t)pulses};
        key = k_spin_lock(&state_lock);
        int rc = enabled ? k_msgq_put(&key_msgq, &item, K_NO_WAIT) : -ENODEV;
        k_spin_unlock(&state_lock, key);
        if (!rc) {
            k_sem_give(&tx_wake_sem);
            lab_nrf24_sync_wake_radio();
        }
        return rc;
    }
#endif
    case ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT:
        key = k_spin_lock(&state_lock);
        latest_batt_level = event->data.battery_event.level;
        batt_pending = true;
        k_spin_unlock(&state_lock, key);
        k_sem_give(&tx_wake_sem);
        return 0;
    default:
        return 0;
    }
}

static int lab_rf24_periph_set_enabled(bool en) {
    /* A no-op enable/disable must not fire status_cb. The peripheral transport
     * selector disables the old transport while it is still the active pointer,
     * and that callback synchronously re-enters the selector; re-firing here
     * turns it into unbounded recursion. It only bites the path where the split
     * role does NOT change (e.g. a peripheral rebooting straight into BLE),
     * which is exactly the right half. */
    k_mutex_lock(&tx_mutex, K_FOREVER);
    if (en == enabled) {
        k_mutex_unlock(&tx_mutex);
        return 0;
    }
    if (en) {
        int rc = lab_nrf24_init();
        if (rc) {
            LOG_ERR("nRF24 init failed: %d", rc);
            k_mutex_unlock(&tx_mutex);
            return rc;
        }
        k_timer_start(&keepalive_timer, K_MSEC(CONFIG_LAB_RF24_KEEPALIVE_MS),
                      K_MSEC(CONFIG_LAB_RF24_KEEPALIVE_MS));
#if IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING)
        /* Seed + replay the current level so a central that missed the
         * change-gated report (or rebooted) recovers on mode entry. Only
         * flags state under the spinlock; the send is in tx_loop. */
        k_spinlock_key_t bkey = k_spin_lock(&state_lock);
        latest_batt_level = zmk_battery_state_of_charge();
        batt_pending = true;
        last_batt_replay_ms = k_uptime_get();
        k_spin_unlock(&state_lock, bkey);
#endif
        /* Boot snapshot: the first heartbeat carries the current bitmap so a
         * rebooted central heals within one interval instead of waiting. */
        struct tx_item snap = {.kind = TX_KEEPALIVE};
        k_msgq_put(&tele_msgq, &snap, K_NO_WAIT);
        k_sem_give(&tx_wake_sem);
    } else {
        k_timer_stop(&keepalive_timer);
        /* The lock drains in-flight TX first; end this link with an all-up snapshot.
         * Delivery is best effort, with the central presence timeout as fallback.
         * No extra "leaving" flag: the receiver does not decode one, and the
         * snapshot already carries the empty bitmap it needs. */
#if CONFIG_LAB_RF24_CRYPTO
        send_packet(RF24_POS_KEEPALIVE, RF24_SNAP_MAGIC, 0);
        wireless_disconnect();
#endif
        wireless_radio_stop();
    }
    k_spinlock_key_t key = k_spin_lock(&state_lock);
    if (!en) {
        pressed_bitmap = 0;
        sent_bitmap = 0;
        /* Drop anything queued before the mode switch so a stale key is never
         * transmitted after re-enabling RF24. */
        struct tx_item drop;
        while (k_msgq_get(&key_msgq, &drop, K_NO_WAIT) == 0) {
        }
        while (k_msgq_get(&tele_msgq, &drop, K_NO_WAIT) == 0) {
        }
        k_sem_give(&tx_wake_sem);
    }
    enabled = en;
    k_spin_unlock(&state_lock, key);
    k_mutex_unlock(&tx_mutex);
    if (status_cb) {
        status_cb(&lab_rf24_peripheral, lab_rf24_periph_get_status());
    }
    return 0;
}


static int lab_rf24_periph_set_status_cb(zmk_split_transport_peripheral_status_changed_cb_t cb) {
    status_cb = cb;
    return 0;
}

static const struct zmk_split_transport_peripheral_api peripheral_api = {
    .report_event = lab_rf24_periph_report_event,
    .set_enabled = lab_rf24_periph_set_enabled,
    .get_status = lab_rf24_periph_get_status,
    .set_status_callback = lab_rf24_periph_set_status_cb,
};

ZMK_SPLIT_TRANSPORT_PERIPHERAL_REGISTER(lab_rf24_peripheral, &peripheral_api,
                                        CONFIG_LAB_RF24_PRIORITY);

#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
void lab_rf24_sync_wake_tx(void) { k_sem_give(&tx_wake_sem); }
#endif

void lab_rf24_transport_notify_mode(void) {
    if (status_cb) {
        status_cb(&lab_rf24_peripheral, lab_rf24_periph_get_status());
    }
    k_sem_give(&tx_wake_sem);
}

static int lab_rf24_periph_init(void) {
    k_thread_create(&tx_thread, tx_stack, TX_THREAD_STACK, tx_loop, NULL, NULL, NULL,
                    K_PRIO_COOP(7), 0, K_NO_WAIT);
    return 0;
}

SYS_INIT(lab_rf24_periph_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
