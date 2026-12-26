// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

// Fail exactly one growth without depending on host allocation limits.
static unsigned attempts;
static void *resize(void *data, size_t bytes) {
    return ++attempts == 2 ? NULL : realloc(data, bytes);
}

#define realloc resize
#include "../../../Support/include/cloth/native_buffer.h"
#undef realloc

int main(void) {
    ClothNativeBuffer storage = {0};
    uintptr_t handle = (uintptr_t)&storage;
    assert(!reserveNative(0, 1, 1));
    assert(!reserveNative(handle, 0, 1));
    assert(!reserveNative(handle, SIZE_MAX, 2));
    assert(attempts == 0);

    uint64_t *words = reserveNative(handle, 2, sizeof(*words));
    assert(words);
    words[0] = 42;
    assert(!reserveNative(handle, 0, 1));
    assert(reserveNative(handle, 3, 1) == words);
    assert(storage.size == 3 && storage.capacity == 16);
    assert(reserveNative(handle, 4, sizeof(uint32_t)) == words);
    assert(attempts == 1);

    assert(!reserveNative(handle, 17, 1));
    assert(storage.data == words && storage.size == 16 && storage.capacity == 16);
    assert(reserveNative(handle, 2, sizeof(*words)) == words && words[0] == 42);
    assert(reserveNative(handle, 17, 1));
    assert(attempts == 3 && storage.size == 17);

    uint8_t *external = malloc(42);
    assert(external);
    external[0] = 7;
    adoptNative(&storage, external, 42);
    assert(storage.size == 42 && storage.capacity == 42);
    assert(reserveNative(handle, 42, 1) == external && external[0] == 7);
    assert(attempts == 3);
    free(storage.data);
    return 0;
}
