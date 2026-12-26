// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/object.h>

#include <assert.h>
#include <string.h>

static uint8_t less (const void *left, const void *right) {
	uint64_t a, b;
	memcpy(&a, left, sizeof(a));
	memcpy(&b, right, sizeof(b));
	return a < b;
}

static const char                   concrete, number, constraint;
static const ClothOrderedNumberType type = { .type = { .views = { &concrete, &number }, .bytes = sizeof(uint64_t) }, .less = less };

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
	assert(clothRtObjectHasState(same, &constraint, 0));
	assert(!clothRtObjectHasState(same, &number, 0));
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

	// Both constructors and explicit copies own a reference until dropped.
	uint64_t first = box(123), second = box(123), higher = box(124);
	assert(first == second);
	clothRtNumberRetain(first);
	clothRtNumberDrop(first);
	clothRtNumberDrop(second);
	assert(clothRtNumberOrdered(first, higher, 0));
	assert(!clothRtNumberOrdered(higher, first, 1));
	clothRtNumberDrop(higher);
	clothRtNumberDrop(first);
	uint64_t fresh = box(123);
	assert(fresh != first);
	clothRtNumberDrop(fresh);
	return 0;
}
