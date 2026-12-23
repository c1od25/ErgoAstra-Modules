#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
typedef int (*settings_read_cb)(void *, void *, size_t);
extern int test_saved_count;
extern uint8_t test_saved_mode;
static inline int settings_save_one(const char *n, const void *v, size_t l) { (void)n; if (l) test_saved_mode = *(const uint8_t *)v; test_saved_count++; return 0; }
static inline int settings_name_steq(const char *n, const char *want, const char **next) { *next = NULL; return strcmp(n, want) == 0; }
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
