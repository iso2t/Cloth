// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <stdlib.h>

// Compile the conversion, text and array runtimes with the same counter.
// This catches intermediate strings and array growth as well as word buffers.
extern size_t decimalAllocations;

#define malloc(size)         (++decimalAllocations, malloc(size))
#define calloc(count, size)  (++decimalAllocations, calloc(count, size))
#define realloc(block, size) (++decimalAllocations, realloc(block, size))
