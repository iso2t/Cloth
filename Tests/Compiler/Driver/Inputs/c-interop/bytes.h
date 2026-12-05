// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef METER_BYTES_H
#define METER_BYTES_H
#include <stddef.h>

typedef unsigned char meter_byte;
typedef size_t        meter_count;
unsigned int          meter_checksum (const meter_byte *data, meter_count length, unsigned int seed);
#endif
