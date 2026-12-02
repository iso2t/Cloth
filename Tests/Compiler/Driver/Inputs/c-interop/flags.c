// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "flags.h"

meter_flag meter_invert(meter_flag value) {
    return !value;
}

int meter_score(bool first, int base, _Bool last) {
    return base + first + 2 * last;
}
