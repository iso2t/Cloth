// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "bytes.h"

int main(void) {
    const meter_byte data[] = {0, 255, 7};
    return meter_checksum(NULL, 0, 2) == 2 && meter_checksum(data, sizeof data, 2) == 826 ? 42 : 1;
}
