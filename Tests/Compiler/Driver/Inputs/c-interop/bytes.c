// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "bytes.h"

unsigned int meter_checksum(const meter_byte *data, meter_count length, unsigned int seed) {
    if (length == 0 && data != NULL) return ~0u;
    for (meter_count i = 0; i < length; ++i) seed = seed * 3u + data[i];
    return seed;
}
