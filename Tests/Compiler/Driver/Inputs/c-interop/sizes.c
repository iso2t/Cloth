// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "sizes.h"

meter_count meter_advance_count (meter_count start, unsigned int step) {
		return start + step;
}
