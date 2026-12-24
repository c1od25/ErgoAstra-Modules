/* SPDX-License-Identifier: MIT */
#include <zmk/keymap.h>
#include <zmk/physical_layouts.h>
#include <zmk/studio/rpc.h>
#include "lab_settings_subtree.h"

#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
#include <rf24_keymap_sync.h>
#endif

#define LAB_STOCK_LAYER_NAME(node) DT_PROP_OR(node, display_name, DT_PROP_OR(node, label, ""))
static const char *const stock_layer_names[] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(LAB_STOCK_LAYER_NAME, (, ))};

static int lab_prepare_settings_reset(void) {
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
    /* RPC holds the keymap lock; do not change settings while a key is held. */
    if (!zmk_keymap_is_quiescent()) {
        return -EBUSY;
    }
#endif
    int ret = lab_clear_settings_subtree("keymap");
    if (!ret) {
        ret = lab_clear_settings_subtree("physical_layouts");
    }
    if (!ret) {
        ret = zmk_physical_layouts_revert_selected();
    }
    /* The stock reset callback restores bindings and order, but not RAM names. */
    for (size_t i = 0; !ret && i < ARRAY_SIZE(stock_layer_names); i++) {
        if (strcmp(zmk_keymap_layer_name(i), stock_layer_names[i])) {
            ret = zmk_keymap_set_layer_name(i, stock_layer_names[i], strlen(stock_layer_names[i]));
        }
    }
#if IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_SYNC)
    if (!ret) {
        lab_rf24_sync_prepare_settings_reset();
    }
#else
    if (!ret) {
        ret = lab_clear_settings_subtree("lab_keymap");
    }
#endif
    return ret;
}

/* The reset iterable is name-sorted. Run before the keymap callback so old
 * out-of-range records never reach its current-layout change bitmap. */
ZMK_RPC_SUBSYSTEM_SETTINGS_RESET(lab_prepare, lab_prepare_settings_reset);
