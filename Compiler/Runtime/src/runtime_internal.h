// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/runtime/Components.rst

#pragma once

#include <cloth/object.h>
#include <cloth/text.h>

#include <stdbool.h>
#include <stdio.h>

// The tag belongs to the handle and is accessed under the same registry lock.
typedef void (*ClothTaggedOperation)(void **resource, uint8_t *tag, void *argument);
void clothTaggedResource (uint64_t handle, ClothTaggedOperation operation, void *argument, ClothDispose dispose);

// Only the runtime can initialize unpublished storage. No writable address
// escapes to Cloth or to a consumer of the public text ABI.
bool clothReadText (FILE *stream, size_t limit, size_t hint, ClothText *out, uint8_t *valid);
#ifdef _WIN32
bool clothArgumentText (ClothText *out, const wchar_t *source);
#endif
