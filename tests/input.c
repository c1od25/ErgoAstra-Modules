// SPDX-License-Identifier: MIT
#include <assert.h>
#include <errno.h>
#include "eap4.h"

int main(void) {
    struct eap4_input tx = {0}, rx = {0};
    struct eap4_message msg;
    struct eap4_recovery plan;
    assert(eap4_edge(&tx, EAP4_POSITIONS, true, 0) == -EINVAL);
    assert(eap4_edge(&tx, 47, true, 1) == 0);
    assert(eap4_edge(&tx, 47, true, 2) == -EALREADY);
    assert(eap4_edge(&tx, 47, false, 3) == 0);
    eap4_pack(&tx, false, &msg);
    assert(eap4_recover(&rx, &msg, &plan) == 0);
    assert(!plan.gap && plan.count == 2 && rx.held == 0);
    assert(plan.edges[0] == 0xb0 && plan.edges[1] == 0x30);
    assert(eap4_recover(&rx, &msg, &plan) == -EALREADY);

    assert(eap4_edge(&tx, 0, true, 4) == 0);
    eap4_pack(&tx, true, &msg);
    msg.len--;
    assert(eap4_recover(&rx, &msg, &plan) == -EINVAL);
    assert(rx.seq == 2 && rx.held == 0);
    msg.len++;
    assert(eap4_recover(&rx, &msg, &plan) == 0);
    assert(plan.gap && plan.changed == 1 && rx.held == 1);
}
