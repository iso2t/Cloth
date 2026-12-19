// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cloth/text.h>
#include <stdio.h>
#include <stdlib.h>

// Only object.c is compiled with this header. The fixture allocates scalar cells.
static size_t allocations, releases;

static void *countCalloc (size_t count, size_t bytes) {
	void *block = calloc(count, bytes);
	if (block) ++allocations;
	return block;
}

static void countFree (void *block) {
	if (block) ++releases;
	free(block);
}

void clothRtTextWrite (const ClothText *label, uint8_t newline) {
	(void)newline;
	printf("%.*s %zu/%zu\n", (int)label->length, (const char *)label->data, allocations, releases);
}

#define calloc countCalloc
#define free   countFree
