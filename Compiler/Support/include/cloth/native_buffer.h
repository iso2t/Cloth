// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/runtime/Buffers.rst

#ifndef CLOTH_SUPPORT_NATIVE_BUFFER_H
#define CLOTH_SUPPORT_NATIVE_BUFFER_H

#include <stdint.h>
#include <stdlib.h>

// NativeBuffer owns the descriptor and its storage. Only the native
// helper knows the element width and, in some cases, the element count.
typedef struct {
    void *data;
    size_t size, capacity;
} ClothNativeBuffer;

// The result is uninitialized. Use it before the next reserve or adopt.
// Keep the original storage attached to its owner if growth fails.
static inline void *reserveNative(uintptr_t handle, size_t count, size_t width) {
    ClothNativeBuffer *buffer = (ClothNativeBuffer *)handle;
    if (!buffer || !count || !width || count > SIZE_MAX / width) return NULL;
    size_t bytes = count * width;
    if (bytes > buffer->capacity) {
        void *next = realloc(buffer->data, bytes);
        if (!next) return NULL;
        buffer->data = next;
        buffer->capacity = bytes;
    }
    buffer->size = bytes;
    return buffer->data;
}

// Transfer a separate, malloc-compatible allocation to an existing owner.
// The caller gives up the allocation and all views of the previous storage.
static inline void adoptNative(ClothNativeBuffer *buffer, void *data, size_t bytes) {
    free(buffer->data);
    buffer->data = data;
    buffer->size = buffer->capacity = bytes;
}

#endif
