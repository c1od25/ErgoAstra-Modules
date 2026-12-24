/* SPDX-License-Identifier: MIT */
#pragma once

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/settings/settings.h>

/* Batch names in BSS; the Studio dispatcher serializes settings reset. FCB
 * scans flash to filter old records, so a full scan per deleted key is costly. */
#define LAB_DELETE_BATCH_SIZE 32

static struct {
    const char *subtree;
    char names[LAB_DELETE_BATCH_SIZE][SETTINGS_MAX_NAME_LEN + 1];
    size_t count;
    int error;
} delete_batch;

static int find_setting(const char *key, size_t len, settings_read_cb read, void *arg,
                        void *context) {
    (void)read;
    (void)arg;
    (void)context;
    if (!len || delete_batch.count == LAB_DELETE_BATCH_SIZE || delete_batch.error) {
        return 0;
    }
    char *name = delete_batch.names[delete_batch.count];
    size_t size = sizeof(delete_batch.names[0]);
    int n = key ? snprintf(name, size, "%s/%s", delete_batch.subtree, key)
                : snprintf(name, size, "%s", delete_batch.subtree);
    if (n < 0 || (size_t)n >= size) {
        delete_batch.error = -ENAMETOOLONG;
    } else {
        delete_batch.count++;
    }
    return 0;
}

static int lab_clear_settings_subtree(const char *subtree) {
    char previous[SETTINGS_MAX_NAME_LEN + 1] = {0};
    for (;;) {
        delete_batch.subtree = subtree;
        delete_batch.count = 0;
        delete_batch.error = 0;
        int ret = settings_load_subtree_direct(subtree, find_setting, NULL);
        if (ret || delete_batch.error || !delete_batch.count) {
            return ret ? ret : delete_batch.error;
        }
        if (!strcmp(previous, delete_batch.names[0])) {
            return -EIO;
        }
        /* Delete outside the load callback: FCB may compact on writes. */
        for (size_t i = 0; i < delete_batch.count; i++) {
            ret = settings_delete(delete_batch.names[i]);
            if (ret) {
                return ret;
            }
        }
        strcpy(previous, delete_batch.names[0]);
    }
}
