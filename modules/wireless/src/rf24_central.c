/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <string.h>
#include <errno.h>

LOG_MODULE_REGISTER(lab_rf24_central, CONFIG_LOG_DEFAULT_LEVEL);

#include <zmk/split/transport/central.h>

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
#include "rf24_central.h"

#include <zmk_feature_trimode/mode.h>
#include "rf24_crypto.h"
#include "rf24_radio.h"
#include "session.h"
#include "eap4_schedule.h"
#define SOURCE_COUNT 2
struct rf24_rx_packet {
    bool input;
    struct wireless_update update;
    uint8_t air[RF24_AIR_PKT_LEN];
};

K_MSGQ_DEFINE(rx_msgq, sizeof(struct rf24_rx_packet), 32, 4);

static bool enabled;
static zmk_split_transport_central_status_changed_cb_t status_cb;
static uint32_t last_seen_ms[SOURCE_COUNT];
static uint64_t last_bmp[SOURCE_COUNT];

/* Shallow-sleep state per source (heartbeat RF24_HB_IDLE). A key event wakes
 * the source; a battery replay is not activity. Read by the dongle screen to
 * fade the accent only when BOTH halves are asleep. */
static bool source_idle[SOURCE_COUNT];
static struct lab_rf24_last_key last_key;

static void rx_process_work(struct k_work *work);
K_WORK_DEFINE(rx_process, rx_process_work);

#if RF24_BUFFERED_PRX
K_THREAD_STACK_DEFINE(nrf24_rx_stack, CONFIG_LAB_RF24_RX_STACK_SIZE);
static struct k_thread nrf24_rx_thread;
#endif
static enum zmk_split_transport_connections_status current_connections =
    ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_DISCONNECTED;

extern struct zmk_split_transport_central lab_rf24_transport;

/* Reconcile one source against an absolute pressed bitmap (heartbeat
 * snapshot, or 0 on presence timeout). Emits standard position events for
 * every changed bit along the normal keymap -> HID path. */
static void central_apply_bitmap(uint8_t src, uint64_t bmp) {
    uint64_t diff = bmp ^ last_bmp[src];
    if (diff == 0) {
        return;
    }
    for (uint8_t i = 0; i < RF24_SNAP_POS_MAX; i++) {
        if (diff & (UINT64_C(1) << i)) {
            int position = air_position(src, i, true);
            if (position < 0) {
                continue;
            }
            struct zmk_split_transport_peripheral_event ev = {
                .type = ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_KEY_POSITION_EVENT,
                .data = {.key_position_event = {.position = position,
                                                .pressed = (bmp & (UINT64_C(1) << i)) ? 1 : 0}},
            };
            zmk_split_transport_central_peripheral_event_handler(&lab_rf24_transport, src, ev);
        }
    }
    last_bmp[src] = bmp;
}

static bool source_seen_at(uint8_t side, uint32_t now) {
    uint32_t window = source_idle[side] ? WIRELESS_IDLE_WINDOW_MS : CONFIG_LAB_RF24_SEEN_WINDOW_MS;
    return last_seen_ms[side] && now - last_seen_ms[side] < window;
}

static int lab_rf24_central_get_available_source_ids(uint8_t *sources) {
    uint32_t now = k_uptime_get_32();
    int count = 0;
    for (int i = 0; i < SOURCE_COUNT; i++) {
        if (source_seen_at(i, now)) {
            sources[count++] = (uint8_t)i;
        }
    }
    return count;
}

static struct zmk_split_transport_status lab_rf24_central_get_status(void) {
    return (struct zmk_split_transport_status){
        .available = true,
        .enabled = enabled,
        .connections = current_connections,
    };
}

static void check_connections_work(struct k_work *work) {
    ARG_UNUSED(work);
    uint32_t now = k_uptime_get_32();
    bool any = false;
    bool all = true;
    for (int i = 0; i < SOURCE_COUNT; i++) {
        bool seen = source_seen_at(i, now);
        any |= seen;
        all &= seen;
        /* Presence timeout: release whatever this source was holding so a
         * dead half cannot leave a stuck key. The next snapshot re-presses
         * keys that are genuinely still held. */
        if (last_bmp[i] && now - last_seen_ms[i] >= CONFIG_LAB_RF24_SEEN_WINDOW_MS) {
            central_apply_bitmap((uint8_t)i, 0);
        }
        if (!seen) {
            source_idle[i] = false;
        }
    }

    enum zmk_split_transport_connections_status next =
        !any  ? ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_DISCONNECTED
        : all ? ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_ALL_CONNECTED
              : ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_SOME_CONNECTED;

    bool changed = next != current_connections;
    current_connections = next;
    if (changed && status_cb) {
        status_cb(&lab_rf24_transport, lab_rf24_central_get_status());
    }
}
K_WORK_DEFINE(connections_work, check_connections_work);

static void seen_timer_expired(struct k_timer *timer) {
    ARG_UNUSED(timer);
    k_work_submit(&connections_work);
}
K_TIMER_DEFINE(seen_timer, seen_timer_expired, NULL);

static void nrf24_rx_loop(void *a, void *b, void *c) {
    struct eap4_schedule schedule = {0};
    for (;;) {
        struct wireless_frame frame;
        int rc = wireless_radio_receive(&frame);
        if (rc == -ENOENT) {
            if (eap4_background(&schedule, false, lab_rf24_sync_reply_step,
                                lab_rf24_wireless_reply_step)) {
                wireless_restore_feedback();
            } else {
                lab_nrf24_wait_rx();
            }
            continue;
        }
        if (rc) {
            k_sleep(K_MSEC(1));
            continue;
        }
        struct rf24_rx_packet packet = {0};
        if (frame.pipe == WIRELESS_MANAGEMENT && frame.len == sizeof(packet.air)) {
            memcpy(packet.air, frame.data, sizeof(packet.air));
        } else if (!wireless_receive_keys(&frame, &packet.update)) {
            packet.input = true;
        } else {
            continue;
        }
        if (!k_msgq_put(&rx_msgq, &packet, K_NO_WAIT)) {
            k_work_submit(&rx_process);
        }
    }
}
static void drain_rx(void) {
    struct rf24_rx_packet packet;
    uint8_t pkt[RF24_CRYPT_PT_LEN];
    unsigned int pending = k_msgq_num_used_get(&rx_msgq);
    while (pending-- && k_msgq_get(&rx_msgq, &packet, K_NO_WAIT) == 0) {
        if (packet.input) {
            const struct wireless_update *u = &packet.update;
            uint8_t side = u->side;
            last_seen_ms[side] = k_uptime_get_32();
            source_idle[side] = u->idle;
            if (!u->plan.gap && last_bmp[side] == u->before) {
                for (unsigned i = 0; i < u->plan.count; ++i) {
                    uint8_t edge = u->plan.edges[i];
                    uint8_t pos = (edge & 127) - 1;
                    last_key = (struct lab_rf24_last_key){
                        .valid = true, .source_id = side, .position = pos,
                        .pressed = !!(edge & 128),
                    };
                    uint64_t state = (edge & 128) ? last_bmp[side] | BIT64(pos)
                                                  : last_bmp[side] & ~BIT64(pos);
                    central_apply_bitmap(side, state);
                }
            }
            central_apply_bitmap(side, u->held);
            continue;
        }
        const uint8_t *air = packet.air;
        if (lab_rf24_crypto_decrypt(air, pkt)) {
            /* Wrong key / corruption / non-crypto peer: fail closed. */
            LOG_DBG("rf24 crypto decrypt failed, packet dropped");
            continue;
        }
#if IS_ENABLED(CONFIG_LAB_RF24_WIRELESS_SETTINGS)
        if (pkt[2] == RF24_WIRELESS_KIND && (pkt[3] & 15) == SYNC_WIRELESS_SETTINGS) {
            lab_rf24_wireless_receive(air, pkt);
            continue;
        }
#endif
        /* Config traffic must not update key dedup, presence, idle or battery. */
        if (pkt[2] == RF24_SYNC_KIND || pkt[2] == RF24_SYNC_LEGACY_KIND) {
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
            if (pkt[2] == RF24_SYNC_KIND && (pkt[3] & 15) == ZSB_SYNC_OUTPUT) {
                int pos = air_position(pkt[0], pkt[1], true);
                if (pos >= 0) {
                    pkt[1] = zsb_output_query(pos);
                    lab_rf24_sync_receive_request(pkt, air);
                }
            } else if (pkt[2] == RF24_SYNC_KIND) {
                lab_rf24_sync_receive_request(pkt, air);
            }
#endif
            continue;
        }
        uint8_t src = pkt[0], kind = pkt[2], data = pkt[3];
        if (src >= SOURCE_COUNT) {
            continue;
        }
        if (kind == RF24_POS_BATTERY) {
            struct zmk_split_transport_peripheral_event ev = {
                .type = ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT,
                .data = {.battery_event = {.level = data}},
            };
            int rc =
                zmk_split_transport_central_peripheral_event_handler(&lab_rf24_transport, src, ev);
            LOG_DBG("rf24 battery forward src=%u level=%u rc=%d", src, data, rc);
            continue;
        }

#if CONFIG_LAB_RF24_NATIVE_ESB
        if (kind == RF24_EC11_KIND) {
            int half_degrees = (int8_t)data * 9;
            struct zmk_split_transport_peripheral_event sensor = {
                .type = ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_SENSOR_EVENT,
                .data.sensor_event.channel_data = {
                    .channel = SENSOR_CHAN_ROTATION,
                    .value = {half_degrees / 2, (half_degrees % 2) * 500000}},
            };
            zmk_split_transport_central_peripheral_event_handler(&lab_rf24_transport, src, sensor);
            continue;
        }
#endif
    }
}

static void rx_process_work(struct k_work *work) {
    drain_rx();
}

static int lab_rf24_central_send_command(uint8_t source,
                                        struct zmk_split_transport_central_command cmd) {
    return -ENOTSUP;
}

static int lab_rf24_central_set_enabled(bool en) {
    if (en && !enabled) {
#if RF24_BUFFERED_PRX
        int rc = lab_nrf24_init();
        if (rc) {
            return rc;
        }
        k_thread_create(&nrf24_rx_thread, nrf24_rx_stack, K_THREAD_STACK_SIZEOF(nrf24_rx_stack),
                        nrf24_rx_loop, NULL, NULL, NULL, K_PRIO_COOP(7), 0, K_NO_WAIT);
#endif
        k_timer_start(&seen_timer, K_MSEC(50), K_MSEC(50));
    } else if (!en && enabled) {
        k_timer_stop(&seen_timer);
    }
    enabled = en;
    return 0;
}

static int lab_rf24_central_set_status_cb(zmk_split_transport_central_status_changed_cb_t cb) {
    status_cb = cb;
    return 0;
}

static const struct zmk_split_transport_central_api central_api = {
    .send_command = lab_rf24_central_send_command,
    .get_available_source_ids = lab_rf24_central_get_available_source_ids,
    .set_enabled = lab_rf24_central_set_enabled,
    .get_status = lab_rf24_central_get_status,
    .set_status_callback = lab_rf24_central_set_status_cb,
};

ZMK_SPLIT_TRANSPORT_CENTRAL_REGISTER(lab_rf24_transport, &central_api, CONFIG_LAB_RF24_PRIORITY);

int8_t lab_rf24_central_source_rssi(uint8_t source_id) {
    return source_id < SOURCE_COUNT ? -127 : 0;
}

bool lab_rf24_central_source_seen(uint8_t source_id) {
    return source_id < SOURCE_COUNT && source_seen_at(source_id, k_uptime_get_32());
}

bool lab_rf24_central_all_idle(void) {
    /* Blue only when every source is both present and in shallow sleep. A half
     * that is off or switched out of 2.4G is not idle, so the accent stays red. */
    return lab_rf24_central_source_seen(0) && lab_rf24_central_source_seen(1) &&
           source_idle[0] && source_idle[1];
}

struct lab_rf24_last_key lab_rf24_central_last_key(void) { return last_key; }
