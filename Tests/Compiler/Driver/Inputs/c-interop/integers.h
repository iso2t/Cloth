// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include <stdint.h>

typedef uint16_t meter_word;

int8_t     flip_i8 (int8_t value);
uint8_t    flip_u8 (uint8_t value);
int16_t    flip_i16 (int16_t value);
meter_word flip_u16 (meter_word value);
int64_t    flip_i64 (int64_t value);
uint64_t   flip_u64 (uint64_t value);
