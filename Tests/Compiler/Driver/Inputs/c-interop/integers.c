// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "integers.h"

int8_t flip_i8 (int8_t value) {
		return -1 - value;
}

uint8_t flip_u8 (uint8_t value) {
		return UINT8_MAX - value;
}

int16_t flip_i16 (int16_t value) {
		return -1 - value;
}

meter_word flip_u16 (meter_word value) {
		return UINT16_MAX - value;
}

int64_t flip_i64 (int64_t value) {
		return -1 - value;
}

uint64_t flip_u64 (uint64_t value) {
		return UINT64_MAX - value;
}
