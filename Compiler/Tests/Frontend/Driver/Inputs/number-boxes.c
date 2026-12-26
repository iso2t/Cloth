// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/object.h>

#include <assert.h>

static const char                   concrete, number, constraint;
static const ClothOrderedNumberType type = { .type = { .views = { &concrete, &number }, .bytes = sizeof(uint64_t) } };

static uint64_t box (uint64_t value) {
	return clothRtNumberBoxOwned(&type, &value, 1);
}

int main (void) {
	assert(!clothRtNumberBoxOwned(&type, NULL, 0));
	assert(!clothRtNumberConstrainOwned(0, &constraint, 0, 0, 0));
	clothRtNumberDrop(0);
	clothRtNumberDrop(42);

	// The same value can occupy all three positions in a bounds snapshot.
	uint64_t value   = box(7);
	uint64_t bounded = clothRtNumberConstrainOwned(value, &constraint, value, value, 1);
	uint64_t same    = clothRtNumberConstrainOwned(value, &constraint, value, value, 1);
	assert(bounded == same);
	clothRtNumberDrop(value);
	clothRtNumberDrop(bounded);
	assert(clothRtNumberIs(same, &concrete, 0, 0));
	assert(clothRtObjectState(same, 0) == &constraint);
	clothRtNumberDrop(same);
	uint64_t next = box(7);
	assert(next != value);
	clothRtNumberDrop(value);
	assert(clothRtNumberIs(next, &concrete, 0, 0));
	clothRtNumberDrop(next);

	// Grow the registry and remove entries from the middle of bucket chains.
	uint64_t     handles[4096];
	const size_t length = sizeof(handles) / sizeof(*handles);
	for (size_t i = 0; i < length; ++i) handles[i] = box(i);
	for (size_t i = 0; i < length; i += 2) clothRtNumberDrop(handles[i]);
	for (size_t i = 0; i < length; ++i) {
		uint64_t current = box(i);
		assert((current == handles[i]) == (i % 2 != 0));
		if (i % 2) clothRtNumberDrop(handles[i]);
		clothRtNumberDrop(current);
	}

	// Older code can keep a previously managed box without releasing it.
	uint64_t bits    = 123;
	uint64_t managed = box(bits);
	uint64_t old     = clothRtNumberBoxOrdered(&type, &bits, 1);
	assert(old == managed);
	clothRtNumberDrop(managed);
	clothRtNumberDrop(old);
	assert(clothRtNumberIs(old, &concrete, 0, 0));
	return 0;
}
