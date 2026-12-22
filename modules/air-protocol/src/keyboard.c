/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include "eap4_keyboard.h"
#include "eap4_service.h"

int eap4_keyboard_start(struct eap4_keyboard *k, enum eap4_product product,
                        enum eap4_node half, bool receiver, const uint8_t root[16],
                        int (*entropy)(uint8_t out[16]), uint32_t now, uint32_t timeout) {
    if ((half != EAP4_LEFT && half != EAP4_RIGHT) || !timeout || timeout > INT32_MAX) {
        return -EINVAL;
    }
    uint8_t caps = EAP4_KEYS;
#if !defined(CONFIG_EA_NATIVE_WIRELESS)
    if (product == EAP4_EA3) {
        caps |= EAP4_FOUR_CHANNEL;
    }
#endif
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
    caps |= EAP4_MANAGEMENT;
#endif
    int rc = eap4_begin(&k->session, product, receiver ? EAP4_RECEIVER : half,
                         receiver ? half : EAP4_RECEIVER, caps, caps, root, entropy);
    if (!rc) {
        k->last_rx = now;
        k->timeout = timeout;
        k->receiver = receiver;
        k->idle = false;
        memset(&k->stats, 0, sizeof(k->stats));
        /* A held baseline has no replayable edges. Reserve a sequence step so
         * even a lost first frame forces bitmap reconciliation on reconnect. */
        uint64_t held = receiver ? 0 : k->keys.held;
        k->keys = (struct eap4_input){.held = held, .seq = !!held, .time_ms = now};
    }
    return rc;
}

uint64_t eap4_keyboard_stop(struct eap4_keyboard *k) {
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
    if (k->session.phase != EAP4_OFF) {
        eap4_management_down(k->receiver ? k->session.link.peer : k->session.link.local);
    }
#endif
    uint64_t release = k->receiver ? k->keys.held : 0;
    eap4_end(&k->session);
    if (k->receiver) {
        k->keys = (struct eap4_input){0};
    }
    return release;
}

bool eap4_keyboard_due(const struct eap4_keyboard *k, uint32_t now) {
    return k->session.phase == EAP4_OFF || now - k->last_rx >= k->timeout ||
           k->session.link.sent >= UINT32_MAX - 1 || k->session.link.received >= UINT32_MAX - 1;
}

int eap4_keyboard_bitmap(struct eap4_keyboard *k, uint64_t held, uint32_t now) {
    if (k->receiver || held >> EAP4_POSITIONS) {
        return -EINVAL;
    }
    uint64_t diff = k->keys.held ^ held;
    if (diff && !(diff & (diff - 1))) {
        return eap4_edge(&k->keys, __builtin_ctzll(diff), !!(held & diff), now);
    }
    if (diff) {
        /* A producer overrun has no replayable order. Force reconciliation. */
        k->keys = (struct eap4_input){.held = held, .seq = k->keys.seq + 1, .time_ms = now};
    }
    return 0;
}

static void put32(uint8_t *p, uint32_t v) {
    for (unsigned i = 0; i < 4; i++) {
        p[i] = v >> (8 * i);
    }
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

int eap4_keyboard_tx(struct eap4_keyboard *k, uint32_t now, uint8_t out[EAP4_MAX]) {
    if (eap4_keyboard_due(k, now)) {
        return -ETIMEDOUT;
    }
    struct eap4_session *s = &k->session;
    if (s->phase == EAP4_WAIT_HELLO) {
        return -EAGAIN;
    }
    if (s->phase != EAP4_ESTABLISHED) {
        memcpy(out, s->outgoing, EAP4_MAX);
        return EAP4_MAX;
    }
    struct eap4_message m;
    if (k->receiver) {
        m = (struct eap4_message){.type = EAP4_STATUS, .len = 2,
                                  .body = {k->keys.seq, k->keys.seq >> 8}};
        if (s->agreed & EAP4_MANAGEMENT) {
            m.type = EAP4_TIME;
            m.len = 12;
            put32(m.body + 2, s->link.received);
            put32(m.body + 6, k->last_rx);
            if (s->product == EAP4_EA3) {
                m.body[10] = k->stats.slot;
                m.body[11] = k->stats.slot >> 8;
            }
        }
    } else {
        /* Heartbeats must retain history: a snapshot could bury a lost tap. */
        eap4_pack(&k->keys, false, &m);
        /* Only prune the prefix covered by an authenticated receiver echo.
         * Keep a full history for discovery, gaps and heartbeat repair. */
        if (s->product == EAP4_EA3 && !k->request_feedback && k->stats.slot) {
            uint16_t pending = k->keys.seq - k->stats.peer_sequence;
            if (pending < EAP4_HISTORY) {
                unsigned count = 0;
                while (count < EAP4_HISTORY && k->keys.edges[count]) {
                    count++;
                }
                if (count >= pending) {
                    memmove(m.body + 10, m.body + 10 + count - pending, pending);
                    m.len = 10 + pending;
                }
            }
        }
        if (s->product == EAP4_EA3 && k->request_feedback) {
            m.flags = EAP4_ACK_REQUEST;
        }
        m.subtype = k->idle && !k->keys.held;
    }
    int rc = eap4_seal(&s->link, &m, out);
    if (rc > 0 && !k->receiver) {
        k->stats.sent_at[s->link.sent & 7] = now;
    }
    return rc;
}

static int accept(struct eap4_keyboard *k, uint32_t now, const uint8_t *frame,
                  size_t len, struct eap4_recovery *plan) {
    if (eap4_keyboard_due(k, now)) {
        return -ETIMEDOUT;
    }
    if (!len) {
        return -EMSGSIZE;
    }
    struct eap4_session *s = &k->session;
    struct eap4_recovery next = {0};
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
    bool established = s->phase == EAP4_ESTABLISHED;
#endif
    if (frame[0] == 0x40) {
        enum eap4_phase before = s->phase;
        int rc = eap4_control(s, frame, len);
        if (rc) {
            return rc;
        }
        /* Cached handshake duplicates may solicit another ACK, but cannot
         * keep a dead peer alive indefinitely. */
        if (before != s->phase) {
            k->last_rx = now;
        }
    } else {
        uint8_t type = k->receiver ? EAP4_INPUT : EAP4_STATUS;
        if (!k->receiver && (s->agreed & EAP4_MANAGEMENT)) {
            type = EAP4_TIME;
        }
        unsigned max_subtype = k->receiver;
        /* Only EA3 input may solicit a distinct downlink. The flag remains
         * part of the authenticated header passed unchanged to eap4_data. */
        uint8_t allowed = k->receiver && s->product == EAP4_EA3 ? EAP4_ACK_REQUEST : 0;
        if ((k->receiver && s->product != EAP4_EA3 && len != EAP4_MAX) ||
            len < 2 || (frame[0] & ~allowed) != (0x40 | (type << 2)) ||
            (frame[1] & 15) > max_subtype) {
            return -EBADMSG;
        }
        struct eap4_message m;
        int rc = eap4_data(s, frame, len, &m);
        if (rc) {
            return rc;
        }
        if (k->receiver) {
            /* CCM authenticates the actual width; expand only after verification. */
            memset(m.body + m.len, 0, EAP4_BODY - m.len);
            m.len = EAP4_BODY;
            bool idle = m.subtype == 1;
            if (idle && memcmp(m.body + 4, (uint8_t[6]){0}, 6)) {
                return -EBADMSG;
            }
            m.subtype = 0;
            rc = eap4_recover(&k->keys, &m, &next);
            if (rc == -EALREADY) {
                /* Only an unchanged, freshly authenticated heartbeat counts. */
                struct eap4_message current;
                eap4_pack(&k->keys, true, &current);
                if (memcmp(current.body, m.body, 2) || memcmp(current.body + 4, m.body + 4, 6)) {
                    return -EBADMSG;
                }
            } else if (rc) {
                return rc;
            }
            k->idle = idle;
        } else {
            k->stats.peer_sequence = m.body[0] | (m.body[1] << 8);
            if (type == EAP4_TIME) {
                uint32_t echo = get32(m.body + 2);
                /* EA3 ACK payloads normally echo an earlier uplink. Never
                 * reuse a previous timing sample for an expired echo. */
                k->stats.slot_echo = 0;
                if (echo && echo <= s->link.sent && s->link.sent - echo < 8) {
                    if (s->product == EAP4_EA3) {
                        k->stats.slot = m.body[10] | (m.body[11] << 8);
                        k->stats.slot_echo = echo;
                    }
                    /* Measure uplink only; preloaded ACK dwell is unbounded.
                     * Minimum transit in each 32-sample window estimates offset. */
                    int32_t sample = (int32_t)(get32(m.body + 6) - k->stats.sent_at[echo & 7]);
                    if (!(k->stats.samples++ & 31) || sample < k->stats.offset_ms) {
                        k->stats.offset_ms = sample;
                    }
                }
            }
        }
        k->last_rx = now;
    }
#if CONFIG_ERGOASTRA_EAP4_UNIFIED
    if (established) {
        eap4_management_seen(k->receiver ? s->link.peer : s->link.local, now);
    } else if (s->phase == EAP4_ESTABLISHED && eap4_management_up(s, now, k->timeout)) {
        eap4_keyboard_stop(k);
        return -EIO;
    }
#endif
    *plan = next;
    return 0;
}

int eap4_keyboard_rx(struct eap4_keyboard *k, uint32_t now, const uint8_t *frame,
                     size_t len, struct eap4_recovery *plan) {
    int rc = accept(k, now, frame, len, plan);
    return rc;
}
