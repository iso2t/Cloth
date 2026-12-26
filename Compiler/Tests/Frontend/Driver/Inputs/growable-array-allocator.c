// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/text.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <growable-array-allocator.h>

static size_t live_allocations;
static size_t total_allocations;
static int    registered;

static void check_at_exit (void) {
	if (live_allocations) {
		fprintf(stderr, "Growable array allocations still live at exit: %zu\n", live_allocations);
		_Exit(2);
	}
	puts("Growable array allocations balanced");
}

void *cloth_test_array_malloc (size_t bytes) {
	if (getenv("CLOTH_TEST_FAIL_ARRAY_ALLOCATION")) return NULL;
	void *memory = malloc(bytes);
	if (memory) {
		if (!registered) {
			if (atexit(check_at_exit) != 0) abort();
			registered = 1;
		}
		++total_allocations;
		++live_allocations;
	}
	return memory;
}

void cloth_test_array_free (void *memory) {
	if (memory) --live_allocations;
	free(memory);
}

#if defined(CLOTH_TEST_REPORT_ARRAY_ALLOCATIONS)
// A transient copy can come and go between two live-count checks.
void clothRtTextWrite (const ClothText *text, uint8_t newline) {
	if (newline) abort();
	printf("%.*s %zu/%zu\n", (int)text->length, text->data, total_allocations, live_allocations);
}
#elif !defined(CLOTH_TEST_ALLOCATION_BALANCE_ONLY)
// The fixture writes a single decimal digit at each allocation checkpoint.
void clothRtTextWrite (const ClothText *text, uint8_t newline) {
	if (newline || text->length != 1 || text->data[0] < '0' || text->data[0] > '9') abort();
	const int expected = text->data[0] - '0';
	if (live_allocations != (size_t)expected) {
		fprintf(stderr, "Expected %d live growable array allocations, found %zu\n", (int)expected, live_allocations);
		_Exit(2);
	}
}
#endif
