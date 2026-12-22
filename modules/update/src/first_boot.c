/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/reboot.h>

#define BUILD_KEY "ea_update/build"
static const char build[] = EA_BUILD_ID;

/* Only reset product preferences. In particular, preserve BT identities,
 * split peers, behavior IDs, physical layouts and both Studio stores. */
static const char *const preferences[] = {
    "lab", "endpoints", "ea3_wireless", "ext_power", "backlight", "rgb",
};

/* The backend owns its iterator during a load. Stage names, never mutate
 * flash in the callback. Keep the batch off the main thread's stack. */
struct scan {
    char names[12][SETTINGS_MAX_NAME_LEN + 1];
    size_t count;
    bool current;
    int error;
};

static int inspect(const char *name, size_t len, settings_read_cb read, void *arg, void *ctx) {
    struct scan *s = ctx;
    if (!strcmp(name, BUILD_KEY)) {
        char saved[sizeof(build) - 1];
        if (len != sizeof(saved) || read(arg, saved, sizeof(saved)) != sizeof(saved)) {
            s->error = -EIO;
        } else {
            s->current = !memcmp(saved, build, sizeof(saved));
        }
    } else if (len) {
        for (size_t i = 0; i < ARRAY_SIZE(preferences); i++) {
            if (settings_name_steq(name, preferences[i], NULL)) {
                if (s->count == ARRAY_SIZE(s->names) || strlen(name) >= sizeof(s->names[0])) {
                    s->error = -E2BIG;
                    break;
                }
                strcpy(s->names[s->count++], name);
                break;
            }
        }
    }
    return 0;
}

static int first_boot(void) {
    static struct scan s;
    int rc = settings_subsys_init();
    if (rc) {
        return rc;
    }
    memset(&s, 0, sizeof(s));
    rc = settings_load_subtree_direct(NULL, inspect, &s);
    if (rc || s.error || s.current) {
        return rc ? rc : s.error;
    }
    for (size_t i = 0; i < s.count; i++) {
        rc = settings_delete(s.names[i]);
        if (rc) {
            return rc;
        }
    }
    rc = settings_save_one(BUILD_KEY, build, sizeof(build) - 1);
    if (rc) {
        return rc;
    }
    memset(&s, 0, sizeof(s));
    rc = settings_load_subtree_direct(NULL, inspect, &s);
    if (rc || !s.current || s.error || s.count) {
        return rc ? rc : -EIO;
    }
    /* No UF2 hint. Let double-reset bootloader windows expire first. */
    k_msleep(1200);
    sys_reboot(SYS_REBOOT_COLD);
    return 0;
}

/* Flash is ready, but neither Bluetooth nor USB has started. */
SYS_INIT(first_boot, APPLICATION, 1);
