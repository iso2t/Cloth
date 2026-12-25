// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

// Only text.c is compiled with this header. Count backing bytes independently of the host allocator.
typedef union {
	max_align_t alignment;
	size_t      bytes;
} TextAllocation;

static size_t liveBytes;
static int    registered;

static void checkReleased (void) {
	if (liveBytes) {
		fprintf(stderr, "%zu text bytes still live at exit\n", liveBytes);
		_Exit(3);
	}
}

static void *countTextAllocation (void *pointer, size_t bytes) {
	if (!registered) {
		if (atexit(checkReleased)) abort();
		registered = 1;
	}
	TextAllocation *previous = pointer ? (TextAllocation *)pointer - 1 : NULL;
	const size_t    oldBytes = previous ? previous->bytes : 0;
	if (bytes > 1024 - (liveBytes - oldBytes)) {
		fputs("discarded lines still own text storage\n", stderr);
		_Exit(4);
	}
	TextAllocation *allocation = realloc(previous, sizeof(*allocation) + bytes);
	if (!allocation) return NULL;
	allocation->bytes = bytes;
	liveBytes         = liveBytes - oldBytes + bytes;
	return allocation + 1;
}

static void freeTextAllocation (void *pointer) {
	if (!pointer) return;
	TextAllocation *allocation = (TextAllocation *)pointer - 1;
	liveBytes -= allocation->bytes;
	// An expired view should fail the content check even if this block is never reused.
	volatile unsigned char *data = pointer;
	for (size_t i = 0; i < allocation->bytes; ++i) data[i] = 0xdd;
	free(allocation);
}

#define malloc(bytes)           countTextAllocation(NULL, bytes)
#define realloc(pointer, bytes) countTextAllocation(pointer, bytes)
#define free                    freeTextAllocation
