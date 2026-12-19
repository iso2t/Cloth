// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include <stdbool.h>

#define METER_ACTIVE 0x100
typedef bool meter_flag;

meter_flag meter_invert (meter_flag value);
int        meter_score (bool first, int base, _Bool last);
