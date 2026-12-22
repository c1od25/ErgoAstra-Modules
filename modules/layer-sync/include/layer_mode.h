/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>

/* Revoke before transport selection; grant only after the wired role is ready. */
void ls_wired_mode(bool enabled);
