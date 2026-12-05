// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "floats.h"

meter_sample meter_negate_sample (meter_sample value) {
		return -value;
}

meter_reading meter_negate_reading (meter_reading value) {
		return -value;
}

double meter_calibrate (float sample, int count, double offset) {
		return (double)sample * count + offset;
}
