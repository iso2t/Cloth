// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <stdlib.h>

// Compile the conversion, text and array runtimes with the same counter.
// This catches intermediate strings and array growth as well as word buffers.
extern size_t formatAllocations;

#define malloc(size)         (++formatAllocations, malloc(size))
#define calloc(count, size)  (++formatAllocations, calloc(count, size))
#define realloc(block, size) (++formatAllocations, realloc(block, size))
