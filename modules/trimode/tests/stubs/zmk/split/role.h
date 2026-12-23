#pragma once
extern int test_central;
#include <stdbool.h>
bool zmk_split_role_is_central(void);
int zmk_split_role_set_central(bool v);
