/* SPDX-License-Identifier: MIT */
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/hwinfo.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/keymap.h>
#include <zmk/matrix.h>
#include <zmk/physical_layouts.h>
#include "rf24_packet.h"
#if !RF24_BUFFERED_PRX
#include <zmk_feature_trimode/mode.h>
#endif
#include "rf24_keymap_sync.h"
#include <studio_behaviors/outputs.h>
#include "rf24_keymap_sync_codec.h"
#include "rf24_crypto.h"
#include "rf24_radio.h"

LOG_MODULE_REGISTER(rf24_keymap_sync, CONFIG_LOG_DEFAULT_LEVEL);
#define LAYERS ZMK_KEYMAP_LAYERS_LEN
#define KEYS ZMK_KEYMAP_LEN
#define NAME_LEN CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN
#define IS_HUB RF24_BUFFERED_PRX
#define KEYMAP_RESET IS_ENABLED(CONFIG_LAB_RF24_KEYMAP_RESET)
#define ORIGIN (IS_HUB ? 2 : CONFIG_LAB_RF24_PERIPHERAL_ID)
#define SETTINGS_PREFIX "ea3_keymap/"
#define SETTINGS_COMMIT SETTINGS_PREFIX "commit"
#define SYNC_START_GRACE_MS 1000
#define SYNC_STORAGE_RETRY_MS 1000
#define SYNC_RADIO_RETRY_MS 1000
#define SYNC_STALL_MS 5000
#define SYNC_PULL_INTERVAL_MS 20
#define SYNC_PING_INTERVAL_MS 1000
#define SYNC_HALF_OFFSET_MS 7
#define RESET_ACTIVE BIT(31)
#define REPLY_TAG_OFFSET (RF24_CRYPT_NONCE_LEN + RF24_CRYPT_PT_LEN)

/* Use the same devicetree data as ZMK's stock keymap without modifying the fork. */
#if !IS_HUB && KEYMAP_RESET
#define STOCK_BINDINGS(node)                                                                        \
    {LISTIFY(DT_PROP_LEN(node, bindings), ZMK_KEYMAP_EXTRACT_BINDING, (, ), node)}
#define STOCK_NAME(node) DT_PROP_OR(node, display_name, DT_PROP_OR(node, label, ""))
static const struct zmk_behavior_binding stock_bindings[LAYERS][KEYS] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(STOCK_BINDINGS, (, ))};
static const char *const stock_names[LAYERS] = {ZMK_KEYMAP_LAYERS_FOREACH_SEP(STOCK_NAME, (, ))};
static const uint8_t stock_order[] = {DT_FOREACH_CHILD_STATUS_OKAY_SEP(DT_INST(0, zmk_keymap),
                                                                        DT_NODE_CHILD_IDX, (, ))};
#endif

struct sync_meta {
    uint32_t clock;
    uint8_t origin;
    uint8_t reserved[3];
    uint8_t order[LAYERS];
    char names[LAYERS][NAME_LEN];
};
struct sync_image {
    uint32_t magic;
    uint16_t schema;
    uint8_t layers;
    uint8_t keys;
    struct sync_meta meta;
    struct rf24_sync_record records[LAYERS][KEYS];
};
#define IMAGE_SIZE ROUND_UP(sizeof(struct sync_image), 8)
#define PAGES (IMAGE_SIZE / 8)
/* FCB records (including the key and framing) must fit one flash sector. */
#define STORE_PART_SIZE 1024
#define STORE_PARTS DIV_ROUND_UP(IMAGE_SIZE, STORE_PART_SIZE)
#define STORE_ALL_PARTS (UINT32_MAX >> (32 - STORE_PARTS))
#define STORE_KEY_SIZE sizeof(SETTINGS_PREFIX "s0_00")
struct store_commit {
    uint32_t slot;
    uint32_t digest;
    uint32_t reset_generation;
};
union sync_blob {
    struct sync_image image;
    uint8_t bytes[IMAGE_SIZE];
};
BUILD_ASSERT(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "wire uses little endian");
BUILD_ASSERT(KEYS == (IS_ENABLED(CONFIG_LAB_RF24_NATIVE_ESB) ? 77 : 71) && LAYERS <= 32 && IMAGE_SIZE <= 32768);
/* All blobs and protocol state are protected by the common keymap lock.
 * Radio owners only touch message queues; no flash work in their threads. */
static union sync_blob current, candidate;
static struct store_commit stored_commit;
static uint32_t stored_parts[2];
static bool commit_loaded, legacy_loaded, present, ready;
static uint8_t active_slot;
static bool reset_pending;
static atomic_t settings_loaded;
static bool startup_pending = true;
static int64_t startup_after;
static int64_t repair_after;
static int64_t radio_retry_after;
static uint32_t digest;
static uint32_t reset_generation;
static uint32_t reset_id;
static bool repair_native;
static bool applied;
static bool have_current;
static atomic_t confirmed[2];
struct sync_message {
    uint8_t packet[12];
    uint8_t nonce[RF24_CRYPT_NONCE_LEN];
};
K_MSGQ_DEFINE(sync_in, sizeof(struct sync_message), 8, 4);
K_MSGQ_DEFINE(sync_out, 12, 1, 4);
struct sync_reply {
    uint8_t half;
    uint8_t air[RF24_CRYPT_AIR_LEN];
};
K_MSGQ_DEFINE(sync_replies, sizeof(struct sync_reply), 2, 4);

static uint32_t blob_hash(const union sync_blob *b) { return crc32_ieee(b->bytes, IMAGE_SIZE); }
static void update_reset_id(void) {
    reset_id = 0;
#if IS_HUB && KEYMAP_RESET
    if (reset_generation & RESET_ACTIVE) {
        uint8_t device_id[16];
        ssize_t size = hwinfo_get_device_id(device_id, sizeof(device_id));
        uint32_t device_hash = size > 0 ? crc32_ieee(device_id, size) : 0;
        reset_id = (device_hash + (reset_generation & ~RESET_ACTIVE)) & ~RESET_ACTIVE;
        reset_id = reset_id ? reset_id : RESET_ACTIVE;
    }
#endif
}
static void init_image(union sync_blob *b) {
    memset(b, 0, sizeof(*b));
    b->image.magic = RF24_SYNC_MAGIC;
    b->image.schema = RF24_SYNC_SCHEMA;
    b->image.layers = LAYERS;
    b->image.keys = KEYS;
}
static size_t part_size(size_t part) {
    return MIN(STORE_PART_SIZE, IMAGE_SIZE - part * STORE_PART_SIZE);
}
static uint32_t behavior_hash(const char *name) {
    return name ? crc32_ieee((const uint8_t *)name, strlen(name)) : 0;
}
static const char *behavior_name(uint32_t hash) {
    const char *found = NULL;
    STRUCT_SECTION_FOREACH(zmk_behavior_ref, ref) {
        if (device_is_ready(ref->device) && behavior_hash(ref->device->name) == hash) {
            /* A collision cannot silently select a different behavior. */
            if (found && strcmp(found, ref->device->name)) {
                return NULL;
            }
            found = ref->device->name;
        }
    }
    return found;
}
static struct zmk_behavior_binding binding_for(const struct rf24_sync_record *r) {
    const char *name = behavior_name(r->behavior);
    return (struct zmk_behavior_binding){
        .behavior_dev = name, .param1 = r->param1, .param2 = r->param2};
}
static bool validate(const union sync_blob *b) {
    const struct sync_image *s = &b->image;
    if (s->magic != RF24_SYNC_MAGIC || s->schema != RF24_SYNC_SCHEMA || s->layers != LAYERS ||
        s->keys != KEYS || s->meta.origin > 2 || s->meta.order[0] == UINT8_MAX) {
        return false;
    }
    uint32_t seen = 0;
    bool end = false;
    for (size_t l = 0; l < LAYERS; l++) {
        uint8_t id = s->meta.order[l];
        if (id == UINT8_MAX) {
            end = true;
        } else {
            if (end || id >= LAYERS || (seen & BIT(id))) {
                return false;
            }
            seen |= BIT(id);
        }
        if (!memchr(s->meta.names[l], 0, NAME_LEN)) {
            return false;
        }
        for (size_t k = 0; k < KEYS; k++) {
            const struct rf24_sync_record *r = &s->records[l][k];
            struct zmk_behavior_binding binding = binding_for(r);
            if (r->origin > 2 || !binding.behavior_dev ||
                zmk_behavior_validate_binding(&binding) < 0) {
                return false;
            }
        }
    }
    return true;
}
static void capture(union sync_blob *b, bool initial) {
    uint32_t clock = b->image.meta.clock;
    for (size_t l = 0; l < LAYERS; l++) {
        for (size_t k = 0; k < KEYS; k++) {
            clock = MAX(clock, b->image.records[l][k].clock);
        }
    }
    /* Refuse to wrap the Lamport clock. At one save/second this takes 136 years. */
    if (!initial && clock != UINT32_MAX) {
        clock++;
    }
    bool meta_changed = initial;
    for (size_t l = 0; l < LAYERS; l++) {
        uint8_t id = zmk_keymap_layer_index_to_id(l);
        if (b->image.meta.order[l] != id) {
            meta_changed = true;
        }
        b->image.meta.order[l] = id;
        const char *name = zmk_keymap_layer_name(l);
        if (!name) {
            name = "";
        }
        if (strncmp(b->image.meta.names[l], name, NAME_LEN)) {
            meta_changed = true;
        }
        memset(b->image.meta.names[l], 0, NAME_LEN);
        strncpy(b->image.meta.names[l], name, NAME_LEN - 1);
        for (size_t k = 0; k < KEYS; k++) {
            const struct zmk_behavior_binding *binding = zmk_keymap_get_layer_binding_at_idx(l, k);
            struct rf24_sync_record *r = &b->image.records[l][k];
            uint32_t hash = behavior_hash(binding ? binding->behavior_dev : NULL);
            uint32_t p1 = binding ? binding->param1 : 0, p2 = binding ? binding->param2 : 0;
            if (initial || r->behavior != hash || r->param1 != p1 || r->param2 != p2) {
                *r = (struct rf24_sync_record){.clock = initial ? 0 : clock,
                                              .origin = 2,
                                              .behavior = hash,
                                              .param1 = p1,
                                              .param2 = p2};
            }
        }
    }
    if (meta_changed) {
        b->image.meta.clock = initial ? 0 : clock;
        b->image.meta.origin = 2;
    }
}
static int apply(const union sync_blob *b) {
    /* A native-save retry is only sufficient after every RAM setter succeeds. */
    repair_native = false;
    for (size_t l = 0; l < LAYERS; l++) {
        for (size_t k = 0; k < KEYS; k++) {
            const struct rf24_sync_record *r = &b->image.records[l][k];
            const struct zmk_behavior_binding *old = zmk_keymap_get_layer_binding_at_idx(l, k);
            if (old && behavior_hash(old->behavior_dev) == r->behavior &&
                old->param1 == r->param1 && old->param2 == r->param2) {
                continue;
            }
            int ret = zmk_keymap_set_layer_binding_at_idx(l, k, binding_for(r));
            if (ret < 0) {
                return ret;
            }
        }
        const char *old_name = zmk_keymap_layer_name(l);
        if (!old_name || strcmp(old_name, b->image.meta.names[l])) {
            int ret = zmk_keymap_set_layer_name(l, b->image.meta.names[l], NAME_LEN - 1);
            if (ret < 0) {
                return ret;
            }
        }
    }
    int ret = zmk_keymap_set_layer_order(b->image.meta.order, LAYERS);
    if (ret < 0) {
        return ret;
    }
    ret = zmk_keymap_save_changes();
    repair_native = ret < 0;
    return ret;
}
static int persist_candidate(uint32_t generation) {
    bool changed = !have_current || memcmp(candidate.bytes, current.bytes, IMAGE_SIZE);
    if (!changed && generation == reset_generation) {
        return 0;
    }
    struct store_commit commit = {.slot = changed ? active_slot ^ 1 : active_slot,
                                  .digest = changed ? blob_hash(&candidate) : digest,
                                  .reset_generation = generation};
    for (size_t part = 0; changed && part < STORE_PARTS; part++) {
        char key[STORE_KEY_SIZE] = SETTINGS_PREFIX "s0_00";
        key[sizeof(key) - 5] += commit.slot;
        key[sizeof(key) - 3] += part / 10;
        key[sizeof(key) - 2] += part % 10;
        int ret = settings_save_one(key, candidate.bytes + part * STORE_PART_SIZE, part_size(part));
        if (ret < 0) {
            return ret;
        }
    }
    /* Publish last. A torn write leaves the previous slot authoritative. */
    size_t commit_size = generation ? sizeof(commit) : offsetof(struct store_commit, reset_generation);
    int ret = settings_save_one(SETTINGS_COMMIT, &commit, commit_size);
    if (ret < 0) {
        return ret;
    }
    active_slot = commit.slot;
    current = candidate;
    have_current = true;
    digest = commit.digest;
    reset_generation = generation;
    update_reset_id();
    atomic_set(&confirmed[0], 0);
    atomic_set(&confirmed[1], 0);
    return 0;
}
/* The receiver is the sole editor. Never let a half's old native cache
 * participate in version arbitration or block its first download. */
static int install(const union sync_blob *peer) {
    if (!zmk_keymap_is_quiescent()) {
        return -EBUSY;
    }
    candidate = *peer;
    int ret = persist_candidate(0);
    if (ret < 0) {
        return ret;
    }
    applied = false;
    ret = apply(&current);
    applied = ret == 0;
    return ret;
}

bool lab_rf24_sync_half_confirmed(uint8_t half) {
    return IS_HUB && half < 2 && !lab_rf24_sync_reset_id() && atomic_get(&confirmed[half]);
}
bool lab_rf24_sync_half_reset_confirmed(uint8_t half) {
    return IS_HUB && half < 2 && lab_rf24_sync_reset_id() && atomic_get(&confirmed[half]);
}
uint32_t lab_rf24_sync_reset_id(void) {
    return reset_id;
}
void lab_rf24_sync_prepare_settings_reset(void) { reset_pending = true; }

int zmk_keymap_commit_config(void) {
    bool resetting = reset_pending;
    reset_pending = false;
    if (!IS_HUB) {
        return -ENOTSUP;
    }
    if (!atomic_get(&settings_loaded)) {
        return -EAGAIN;
    }
    bool seed = !ready && !present;
    /* On first boot an explicit save can seed the image. With an existing
     * image, do not publish a native cache that hasn't been reconciled yet. */
    if (!ready && !resetting && !seed) {
        return -EAGAIN;
    }
    if (resetting && !zmk_keymap_is_quiescent()) {
        return -EBUSY;
    }
    bool command_reset = resetting && KEYMAP_RESET;
    bool fresh_image = seed || command_reset || (resetting && !ready && !validate(&current));
    if (fresh_image) {
        init_image(&candidate);
    } else {
        candidate = current;
    }
    /* A reset image has canonical metadata so every half can reconstruct it locally. */
    capture(&candidate, fresh_image);
    if (!validate(&candidate)) {
        return -EINVAL;
    }
    uint32_t generation = startup_pending && commit_loaded ? stored_commit.reset_generation
                                                           : reset_generation;
    generation &= ~RESET_ACTIVE;
    if (command_reset) {
        if (generation == RESET_ACTIVE - 1) {
            return -EOVERFLOW;
        }
        generation = (generation + 1) | RESET_ACTIVE;
    }
    int ret = persist_candidate(generation);
    if (ret < 0) {
        return ret;
    }
    ready = true;
    startup_pending = false;
    if (command_reset) {
        k_msgq_purge(&sync_replies);
    }
    ret = zmk_keymap_save_changes();
    repair_native = ret < 0;
    /* A repeat Save/Reset still needs a fresh report from each half. */
    atomic_set(&confirmed[0], 0);
    atomic_set(&confirmed[1], 0);
    return ret;
}
static int settings_set(const char *name, size_t len, settings_read_cb cb, void *arg) {
    if (!strcmp(name, "commit")) {
        present = true;
        stored_commit.reset_generation = 0;
        const size_t legacy_size = offsetof(struct store_commit, reset_generation);
        commit_loaded = (len == legacy_size || len == sizeof(stored_commit)) &&
                        cb(arg, &stored_commit, len) == (ssize_t)len;
        if (commit_loaded && stored_commit.slot <= 1) {
            active_slot = stored_commit.slot;
        }
        return commit_loaded ? 0 : -EINVAL;
    }
    if (!strcmp(name, "image")) {
        present = true;
        /* The old two-layer record is obsolete on a five-layer build. Its
         * saved native edits will be picked up by the boot capture below. */
        legacy_loaded = !stored_parts[0] && len == IMAGE_SIZE &&
                        cb(arg, current.bytes, IMAGE_SIZE) == IMAGE_SIZE;
        return 0;
    }
    if (strlen(name) != 5 || name[0] != 's' || (name[1] != '0' && name[1] != '1') ||
        name[2] != '_' || name[3] < '0' || name[3] > '9' || name[4] < '0' || name[4] > '9') {
        return -ENOENT;
    }
    unsigned int slot = name[1] - '0';
    size_t part = (name[3] - '0') * 10 + name[4] - '0';
    if (part >= STORE_PARTS) {
        return -EINVAL;
    }
    union sync_blob *blob = slot ? &candidate : &current;
    if (!slot) {
        legacy_loaded = false;
    }
    stored_parts[slot] &= ~BIT(part);
    if (len != part_size(part) || cb(arg, blob->bytes + part * STORE_PART_SIZE, len) != (ssize_t)len) {
        return -EINVAL;
    }
    stored_parts[slot] |= BIT(part);
    return 0;
}
static bool restore_image(void) {
    if (!commit_loaded || stored_commit.slot > 1) {
        return legacy_loaded && validate(&current);
    }
    active_slot = stored_commit.slot;
    const union sync_blob *blob = active_slot ? &candidate : &current;
    if (stored_parts[active_slot] != STORE_ALL_PARTS || blob_hash(blob) != stored_commit.digest ||
        !validate(blob)) {
        return false;
    }
    current = *blob;
    reset_generation = stored_commit.reset_generation;
    update_reset_id();
    return true;
}
SETTINGS_STATIC_HANDLER_DEFINE(rf24_keymap, "ea3_keymap", NULL, settings_set, NULL, NULL);
void zmk_keymap_settings_loaded(void) {
    startup_after = k_uptime_get() + SYNC_START_GRACE_MS;
    atomic_set(&settings_loaded, 1);
}

/* Called only by the sync worker under the keymap lock. The native map stays
 * usable while startup settles, including with the receiver disconnected. */
static void sync_startup_step(int64_t now) {
    if (!atomic_get(&settings_loaded) || !startup_pending || now < startup_after ||
        !zmk_keymap_is_quiescent() ||
        (IS_HUB && zmk_keymap_check_unsaved_changes() > 0)) {
        return;
    }
    startup_pending = false;
    bool loaded = restore_image();
    if (!IS_HUB) {
        /* Even an unreadable or missing old mirror is a valid client state. */
        ready = true;
        if (loaded) {
            have_current = true;
            applied = apply(&current) == 0;
            digest = blob_hash(&current);
        } else {
            /* Start block comparison from the local map, not 780 empty
             * pages. The hub remains authoritative for every changed block. */
            init_image(&current);
            capture(&current, true);
            if (validate(&current)) {
                have_current = applied = true;
                digest = blob_hash(&current);
            }
        }
        return;
    }
    if (!loaded) {
        /* Preserve a valid native map left by the previous firmware, even
         * when its separate sync record is obsolete or unreadable. */
        init_image(&candidate);
        capture(&candidate, true);
        if (validate(&candidate)) {
            uint32_t generation = commit_loaded ? stored_commit.reset_generation & ~RESET_ACTIVE : 0;
            int ret = persist_candidate(generation);
            if (!ret) {
                ready = true;
            } else if (ret != -EINVAL) {
                /* The FCB backend returns EINVAL when no entry fits after
                 * compaction. Avoid an endless flash rotation on boot. */
                startup_pending = true;
                startup_after = now + SYNC_STORAGE_RETRY_MS;
            }
        }
    } else {
        /* Initial application precedes normal synchronization. */
        ready = apply(&current) == 0 || repair_native;
        have_current = ready;
    }
    digest = blob_hash(&current);
    if (!ready && !startup_pending) {
        LOG_ERR("Keymap sync disabled: persisted image unavailable or incompatible");
    }
}

static uint16_t block_end(uint16_t page) {
    uint16_t end = page + RF24_SYNC_BLOCK_PAGES;
    return end < PAGES ? end : PAGES;
}
static uint32_t block_hash(const union sync_blob *image, uint16_t page) {
    return crc32_ieee(image->bytes + page * 8, (block_end(page) - page) * 8);
}
static void info(uint8_t reply[12], uint8_t src) {
    rf24_sync_packet(reply, src, SYNC_INFO, RF24_SYNC_CAP_DELTA);
    sys_put_le32(digest, reply + 4);
    sys_put_le16(IMAGE_SIZE, reply + 8);
    sys_put_le16(RF24_SYNC_SCHEMA, reply + 10);
}
static void queue_reply(const struct sync_reply *frame) {
    if (!k_msgq_put(&sync_replies, frame, K_NO_WAIT)) {
        lab_nrf24_sync_wake_radio();
    }
}

static void hub_receive(const uint8_t pkt[12], const uint8_t nonce[RF24_CRYPT_NONCE_LEN]) {
    uint8_t src = pkt[0], op = pkt[3] & 15, reply[12];
    if (src > 1) {
        return;
    }
    uint16_t page = rf24_sync_page(pkt);
#if KEYMAP_RESET
    if (reset_id) {
        /* While a reset is published, never answer with image data, even to
         * an older half or one in the middle of an earlier download. */
        bool ping = op == SYNC_PING;
        if (repair_native || (ping ? !(page & RF24_SYNC_CAN_RESET) :
                             (op != SYNC_PULL && op != SYNC_BLOCK))) {
            return;
        }
        if (!ping || !(page & RF24_SYNC_APPLIED) || sys_get_le32(pkt + 4) != digest) {
            atomic_set(&confirmed[src], 0);
        }
        if (atomic_get(&confirmed[src])) {
            return;
        }
        if (ping && (page & RF24_SYNC_RESET_APPLIED) && (page & RF24_SYNC_APPLIED) &&
            sys_get_le32(pkt + 8) == reset_id &&
            sys_get_le32(pkt + 4) == digest) {
            atomic_set(&confirmed[src], 1);
            return;
        }
        struct sync_reply frame = {.half = src};
        memcpy(frame.air, nonce, RF24_CRYPT_NONCE_LEN);
        uint8_t *payload = frame.air + RF24_CRYPT_NONCE_LEN;
        rf24_sync_packet(payload, src, SYNC_RESET, 0);
        sys_put_le32(digest, payload + 4);
        sys_put_le32(reset_id, payload + 8);
        /* An old command can't act on a subsequent half request. */
        if (!eap4_command_encode(frame.air)) {
            queue_reply(&frame);
        }
        return;
    }
#else
    ARG_UNUSED(nonce);
#endif
    if (op == SYNC_PING && sys_get_le16(pkt + 8) == IMAGE_SIZE &&
        sys_get_le16(pkt + 10) == RF24_SYNC_SCHEMA) {
        atomic_set(&confirmed[src], (page & RF24_SYNC_APPLIED) && sys_get_le32(pkt + 4) == digest);
    }
    info(reply, src);
    static struct zsb_pending pending[2];
    uint8_t value = op == SYNC_PING ? zsb_take(&pending[src], k_uptime_get()) : 0;
    if (op == ZSB_SYNC_OUTPUT || value) {
        /* Only the hub's own key dispatcher can enqueue this operation.
         * Echo the press nonce inside the encrypted reply; stale downlinks
         * cannot switch another key, another half or the same key twice. */
        rf24_sync_packet(reply, src, ZSB_SYNC_OUTPUT, 0);
        reply[1] = value ? value : zsb_route(pending, src, pkt[1], k_uptime_get());
        memcpy(reply + 4, nonce, RF24_CRYPT_NONCE_LEN);
    } else if (op == SYNC_PULL && sys_get_le32(pkt + 4) == digest && page < PAGES) {
        rf24_sync_packet(reply, src, SYNC_DATA, page);
        memcpy(reply + 4, current.bytes + page * 8, 8);
    } else if (op == SYNC_BLOCK && sys_get_le32(pkt + 4) == digest && page < PAGES &&
               page % RF24_SYNC_BLOCK_PAGES == 0) {
        rf24_sync_packet(reply, src, SYNC_BLOCK_HASH, page);
        sys_put_le32(digest, reply + 4);
        sys_put_le32(block_hash(&current, page), reply + 8);
    } else if (op != SYNC_PING && op != SYNC_PULL && op != SYNC_BLOCK) {
        return;
    }
    struct sync_reply frame = {.half = src};
    if (!lab_rf24_crypto_encrypt_reply(reply, frame.air)) {
        queue_reply(&frame);
    }
}

enum half_phase { HALF_PING, HALF_PULL };
static enum half_phase phase;
static union sync_blob download;
static uint32_t peer_hash;
static uint16_t next_page;
static uint16_t pull_until;
static bool pull_delta;
static int64_t next_request;
static int64_t progress_deadline;
static uint32_t reset_report;

static void half_reset(uint32_t expected_digest, uint32_t id) {
#if !IS_HUB && KEYMAP_RESET
    if (!id || !zmk_keymap_is_quiescent()) {
        return;
    }
    init_image(&candidate);
    candidate.image.meta.origin = 2;
    memset(candidate.image.meta.order, UINT8_MAX, LAYERS);
    memcpy(candidate.image.meta.order, stock_order, sizeof(stock_order));
    for (size_t l = 0; l < LAYERS; l++) {
        strncpy(candidate.image.meta.names[l], stock_names[l], NAME_LEN - 1);
        for (size_t k = 0; k < KEYS; k++) {
            const struct zmk_behavior_binding *binding = &stock_bindings[l][k];
            candidate.image.records[l][k] = (struct rf24_sync_record){
                .origin = 2, .behavior = behavior_hash(binding->behavior_dev),
                .param1 = binding->param1, .param2 = binding->param2};
        }
    }
    if (blob_hash(&candidate) != expected_digest || !validate(&candidate)) {
        return;
    }
    if (id != reset_generation || !applied || digest != expected_digest) {
        if (zmk_physical_layouts_revert_selected() < 0 ||
            zmk_physical_layouts_save_selected() < 0 || persist_candidate(id) < 0) {
            return;
        }
        applied = apply(&current) == 0;
    }
    if (applied) {
        reset_report = id;
        next_request = k_uptime_get();
    }
#else
    ARG_UNUSED(expected_digest);
    ARG_UNUSED(id);
#endif
}

static void half_receive(const uint8_t pkt[12]) {
    uint8_t op = pkt[3] & 15;
    if (pkt[0] != ORIGIN) {
        return;
    }
    if (op == SYNC_RESET && KEYMAP_RESET) {
        phase = HALF_PING;
        reset_report = 0;
        half_reset(sys_get_le32(pkt + 4), sys_get_le32(pkt + 8));
        return;
    }
    if (op == SYNC_INFO && (phase == HALF_PING || phase == HALF_PULL)) {
        if (sys_get_le16(pkt + 8) != IMAGE_SIZE || sys_get_le16(pkt + 10) != RF24_SYNC_SCHEMA) {
            return;
        }
        reset_report = 0;
        uint32_t hash = sys_get_le32(pkt + 4);
        if (applied && hash == digest) {
            phase = HALF_PING;
            next_request = k_uptime_get() + SYNC_PING_INTERVAL_MS + ORIGIN * SYNC_HALF_OFFSET_MS;
        } else if (phase != HALF_PULL || hash != peer_hash) {
            peer_hash = hash;
            next_page = 0;
            pull_until = 0;
            pull_delta = have_current && (rf24_sync_page(pkt) & RF24_SYNC_CAP_DELTA);
            if (pull_delta) {
                download = current;
            }
            phase = HALF_PULL;
            int64_t now = k_uptime_get();
            next_request = MIN(next_request, now + SYNC_PULL_INTERVAL_MS + ORIGIN * SYNC_HALF_OFFSET_MS);
            progress_deadline = now + SYNC_STALL_MS;
        }
    } else if (op == SYNC_BLOCK_HASH && phase == HALF_PULL && pull_delta &&
               next_page < PAGES && next_page == pull_until &&
               rf24_sync_page(pkt) == next_page && sys_get_le32(pkt + 4) == peer_hash) {
        pull_until = block_end(next_page);
        progress_deadline = k_uptime_get() + SYNC_STALL_MS;
        if (block_hash(&download, next_page) == sys_get_le32(pkt + 8)) {
            next_page = pull_until;
        }
    } else if (op == SYNC_DATA && phase == HALF_PULL && next_page < PAGES) {
        if (!pull_delta || next_page < pull_until) {
            uint16_t previous = next_page;
            rf24_sync_receive_page(download.bytes, IMAGE_SIZE, &next_page, rf24_sync_page(pkt), pkt + 4);
            if (next_page != previous) {
                progress_deadline = k_uptime_get() + SYNC_STALL_MS;
            }
        }
    }
}
static void half_request(void) {
    uint8_t pkt[12];
    if (phase == HALF_PULL && k_uptime_get() >= progress_deadline) {
        phase = HALF_PING;
    }
    if (phase == HALF_PULL && next_page == PAGES) {
        if (blob_hash(&download) != peer_hash) {
            if (pull_delta) {
                pull_delta = false;
                next_page = 0;
                progress_deadline = k_uptime_get() + SYNC_STALL_MS;
            } else {
                phase = HALF_PING;
            }
        } else if (validate(&download)) {
            int ret = install(&download);
            if (ret < 0) {
                next_request = k_uptime_get() + SYNC_STORAGE_RETRY_MS;
                return;
            }
            phase = HALF_PING;
        } else {
            phase = HALF_PING;
        }
    }
    uint8_t op = phase == HALF_PULL ? (pull_delta && next_page == pull_until ? SYNC_BLOCK : SYNC_PULL)
                                    : SYNC_PING;
    uint16_t flags = (applied ? RF24_SYNC_APPLIED : 0) | (KEYMAP_RESET ? RF24_SYNC_CAN_RESET : 0) |
                     (reset_report ? RF24_SYNC_RESET_APPLIED : 0);
    rf24_sync_packet(pkt, ORIGIN, op, op == SYNC_PING ? flags : next_page);
    sys_put_le32(op == SYNC_PING ? digest : peer_hash, pkt + 4);
    if (op == SYNC_PING && reset_report) {
        sys_put_le32(reset_report, pkt + 8);
    } else {
        sys_put_le16(IMAGE_SIZE, pkt + 8);
        sys_put_le16(RF24_SYNC_SCHEMA, pkt + 10);
    }
    /* One pending request; a lost reply leaves the cursor unchanged. */
    if (!k_msgq_put(&sync_out, pkt, K_NO_WAIT)) {
        if (op == SYNC_PING) {
            reset_report = 0;
        }
#if !IS_HUB
        lab_rf24_sync_wake_tx();
#endif
    }
}

static bool sync_link_allowed(void) {
#if RF24_BUFFERED_PRX
    return true;
#else
    return zmk_trimode_rf24_available();
#endif
}

static void sync_loop(void *a, void *b, void *c) {
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    struct sync_message message;
    const int64_t idle_wait_ms = IS_HUB ? 100 : 40;
    int64_t wait_ms = idle_wait_ms;
    for (;;) {
        int ret = k_msgq_get(&sync_in, &message, K_MSEC(wait_ms));
        wait_ms = idle_wait_ms;
        if (!atomic_get(&settings_loaded)) {
            continue;
        }
        zmk_keymap_lock();
        int64_t now = k_uptime_get();
        sync_startup_step(now);
        if (ready) {
            if (repair_native && now >= repair_after && zmk_keymap_is_quiescent()) {
                repair_native = zmk_keymap_save_changes() < 0;
                if (!IS_HUB && !repair_native) {
                    applied = true;
                }
                repair_after = k_uptime_get() + SYNC_STORAGE_RETRY_MS;
            }
            if (sync_link_allowed()) {
                if (!ret) {
                    if (IS_HUB) {
                        hub_receive(message.packet, message.nonce);
                    } else {
                        half_receive(message.packet);
                    }
                }
                if (!IS_HUB) {
                    if (k_uptime_get() >= next_request) {
                        half_request();
                        int interval = phase == HALF_PING ? SYNC_PING_INTERVAL_MS : SYNC_PULL_INTERVAL_MS;
                        next_request = MAX(next_request, k_uptime_get() +
                                          interval + ORIGIN * SYNC_HALF_OFFSET_MS);
                    }
                    wait_ms = CLAMP(next_request - k_uptime_get(), 0, idle_wait_ms);
                }
            }
        }
        zmk_keymap_unlock();
    }
}
K_THREAD_DEFINE(rf24_sync_thread, 4096, sync_loop, NULL, NULL, NULL, 10, 0, 0);
void lab_rf24_sync_receive_request(const uint8_t pkt[12], const uint8_t air[RF24_CRYPT_AIR_LEN]) {
    struct sync_message message;
    memcpy(message.packet, pkt, sizeof(message.packet));
    memcpy(message.nonce, air, sizeof(message.nonce));
    k_msgq_put(&sync_in, &message, K_NO_WAIT);
}

static bool read_reset_reply(const uint8_t nonce[RF24_CRYPT_NONCE_LEN],
                             const uint8_t air[RF24_CRYPT_AIR_LEN], uint8_t half, uint8_t pkt[12]) {
#if KEYMAP_RESET
    return !eap4_command_decode(air, nonce, half, SYNC_RESET, pkt);
#else
    ARG_UNUSED(nonce);
    ARG_UNUSED(air);
    ARG_UNUSED(half);
    ARG_UNUSED(pkt);
    return false;
#endif
}

void lab_rf24_sync_tx_step(void) {
    uint8_t pkt[12], air[RF24_CRYPT_AIR_LEN], response[RF24_CRYPT_AIR_LEN];
    if (!sync_link_allowed() || !k_msgq_num_used_get(&sync_out) ||
        k_uptime_get() < radio_retry_after) {
        return;
    }
    if (lab_nrf24_init()) {
        radio_retry_after = k_uptime_get() + SYNC_RADIO_RETRY_MS;
        return;
    }
    if (!k_msgq_get(&sync_out, pkt, K_NO_WAIT) && !lab_rf24_crypto_encrypt(pkt, air) &&
        !lab_nrf24_send(air, sizeof(air)) &&
        lab_nrf24_sync_listen(ORIGIN, response, sizeof(response), true) == sizeof(response)) {
        if (read_reset_reply(air, response, ORIGIN, pkt) ||
            (!lab_rf24_crypto_decrypt_reply(response, pkt) && pkt[2] == RF24_SYNC_KIND &&
             pkt[0] == ORIGIN && (pkt[3] & 15) != SYNC_RESET)) {
            if (pkt[3] == ZSB_SYNC_OUTPUT) {
                zsb_apply_output(zsb_reply_selection(pkt, air, ORIGIN));
                return;
            }
            lab_rf24_sync_receive_request(pkt, air);
        }
    }
}
bool lab_rf24_sync_reply_step(void) {
    struct sync_reply frame;
    if (!k_msgq_get(&sync_replies, &frame, K_NO_WAIT)) {
        lab_nrf24_sync_reply(frame.half, frame.air, sizeof(frame.air));
        return true;
    }
    return false;
}
