/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <zephyr/kernel.h>
#include "layer_direct.h"

void ls_direct_stop(struct ls_direct *d) {
    ls_stop(&d->channel);
    if (!d->owner) {
        return;
    }
    if (d->listening) {
        esb_stop_rx();
        d->listening = false;
    }
    /* MPSL releases the timeslot asynchronously. Bound the wait on mode exit. */
    for (int i = 0; i < 15 && !esb_is_idle(); i++) {
        k_sleep(K_MSEC(1));
    }
    esb_disable();
    const struct ls_radio_owner *owner = d->owner;
    d->owner = NULL;
    owner->release();
}

int ls_direct_start(struct ls_direct *d, const struct ls_radio_owner *owner,
                    enum ls_product product, enum ls_node self, const uint8_t key[16],
                    uint8_t rf_channel, uint32_t now, uint32_t timeout) {
    if (d->owner) {
        return -EBUSY;
    }
    if (!owner || !owner->claim || !owner->release || !owner->notify) {
        return -EINVAL;
    }
    struct ls_route route = ls_route_for(LS_USB_READY, LS_USB_READY);
    int rc = ls_start(&d->channel, product, route, self, key, now, timeout);
    if (rc) {
        return rc;
    }
    rc = owner->claim();
    if (rc) {
        ls_stop(&d->channel);
        return rc;
    }
    struct esb_config config = ESB_DEFAULT_CONFIG;
    config.mode = d->channel.prx ? ESB_MODE_PRX : ESB_MODE_PTX;
    config.tx_mode = ESB_TXMODE_MANUAL;
    config.event_handler = owner->notify;
    config.use_fast_ramp_up = true;
    rc = esb_init(&config);
    if (rc) {
        ls_stop(&d->channel);
        owner->release();
        return rc;
    }
    d->owner = owner;
    /* Dedicated direct-link address, independent of the dongle's input pipes. */
#if defined(CONFIG_ERGOASTRA_EAP4)
    const uint8_t base[] = {0xea, 0x4c, 0x34, product};
#else
    const uint8_t base[] = {0xea, 0x4c, 0x31, product};
#endif
    static const uint8_t prefixes[] = {0xa7, 0x73, 0x8b, 0x4d, 0xb2};
    rc = esb_set_base_address_1(base);
    if (!rc) {
        rc = esb_set_prefixes(prefixes, sizeof(prefixes));
    }
    if (!rc) {
        rc = esb_set_rf_channel(rf_channel);
    }
    if (!rc && d->channel.prx) {
        rc = esb_enable_pipes(1u << LS_NATIVE_RIGHT);
        if (!rc) {
            rc = esb_start_rx();
            d->listening = !rc;
        }
    }
    if (rc) {
        ls_direct_stop(d);
    }
    return rc;
}

int ls_direct_step(struct ls_direct *d, uint32_t now, bool poll_due) {
    struct ls_channel *c = &d->channel;
    if (!d->owner) {
        return -ENOTCONN;
    }
    if (ls_tick(c, now)) {
        ls_direct_stop(d);
        return -ETIMEDOUT;
    }
    bool reply = false;
    /* One bounded FIFO drain per pass. Never preload multiple stale replies. */
    for (unsigned i = 0; i < CONFIG_ESB_RX_FIFO_SIZE; i++) {
        struct ls_packet packet;
        int rc = ls_native_read(&packet);
        if (rc == -ENODATA) {
            break;
        }
        if (rc == -EMSGSIZE) {
            continue;
        }
        if (rc) {
            return rc;
        }
        if (packet.pipe != LS_NATIVE_RIGHT || packet.len != LS_AIR) {
            continue;
        }
        rc = ls_accept(c, packet.data, packet.len, now);
        if (!rc) {
            reply = true;
        } else if (rc != -EBADMSG && rc != -EALREADY) {
            ls_direct_stop(d);
            return rc;
        }
    }
    if (c->prx ? !reply : (!poll_due || !esb_is_idle())) {
        return 0;
    }
    if (!c->prx) {
        /* An exhausted hardware retry leaves the previous poll at FIFO head. */
        int rc = esb_flush_tx();
        if (rc) {
            return rc;
        }
    }
    uint8_t frame[LS_AIR];
    int rc = ls_send(c, frame);
    if (c->phase == LS_STOPPED) {
        ls_direct_stop(d);
        return rc;
    }
    if (!rc) {
        rc = ls_native_queue(LS_NATIVE_RIGHT, frame);
    }
    if (!rc && !c->prx) {
        rc = esb_start_tx();
    }
    return rc;
}
