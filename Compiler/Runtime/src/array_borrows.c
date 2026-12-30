// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/arrays/Borrowing.rst
// See Documentation/internals/backend/Checks.rst
// See Documentation/internals/backend/Threads.rst

#include <cloth/array.h>
#include <runtime.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Only buffers that have lent a cell have an entry. Checking an old address
// consults its integer key and generation without touching freed storage.
typedef struct {
	uintptr_t buffer;
	uint64_t  generation;
} ArrayBorrow;

static ArrayBorrow   *borrows;
static _Atomic size_t count;
static size_t         capacity;
static uint64_t       lastGeneration;
// Generation checks release this lock before a caller accesses an element.
// They detect prior invalidation but do not pin storage through the access.
static atomic_flag    borrowLock = ATOMIC_FLAG_INIT;

static void lockBorrows (void) {
	while (atomic_flag_test_and_set_explicit(&borrowLock, memory_order_acquire)) {
	}
}

static void unlockBorrows (void) {
	atomic_flag_clear_explicit(&borrowLock, memory_order_release);
}

static size_t lowerBound (uintptr_t buffer, size_t size) {
	size_t first = 0;
	while (first < size) {
		const size_t mid = first + (size - first) / 2;
		if (borrows[mid].buffer < buffer)
			first = mid + 1;
		else
			size = mid;
	}
	return first;
}

uint64_t clothRtArrayBorrow (uintptr_t buffer) {
	if (!buffer) return 0;
	lockBorrows();
	const size_t size = atomic_load_explicit(&count, memory_order_relaxed);
	const size_t pos  = lowerBound(buffer, size);
	if (pos == size || borrows[pos].buffer != buffer) {
		if (lastGeneration == UINT64_MAX) {
			unlockBorrows();
			clothRtError("array borrow generation exhausted");
		}
		if (size == capacity) {
			const size_t limit = (size_t)PTRDIFF_MAX / sizeof(*borrows);
			if (capacity >= limit) {
				unlockBorrows();
				clothRtArrayCapacityOverflow();
			}
			const size_t next = capacity ? (capacity > limit / 2 ? limit : capacity * 2) : 16;
			ArrayBorrow *grown = realloc(borrows, next * sizeof(*borrows));
			if (!grown) {
				unlockBorrows();
				clothRtArrayAllocationFailed();
			}
			borrows  = grown;
			capacity = next;
		}
		memmove(borrows + pos + 1, borrows + pos, (size - pos) * sizeof(*borrows));
		borrows[pos] = (ArrayBorrow){ .buffer = buffer, .generation = ++lastGeneration };
		atomic_store_explicit(&count, size + 1, memory_order_relaxed);
	}
	const uint64_t generation = borrows[pos].generation;
	unlockBorrows();
	return generation;
}

void clothRtArrayCheckBorrow (uintptr_t buffer, uint64_t generation) {
	if (!generation) return;
	lockBorrows();
	const size_t size  = atomic_load_explicit(&count, memory_order_relaxed);
	const size_t pos   = lowerBound(buffer, size);
	const int    valid = pos < size && borrows[pos].buffer == buffer && borrows[pos].generation == generation;
	unlockBorrows();
	if (!valid) clothRtError("access to an invalidated array element");
}

uint64_t clothRtArrayBorrowReceiver (ClothArrayReceiverBorrow *record, uint64_t owner, uint8_t access, uintptr_t buffer) {
	*record = (ClothArrayReceiverBorrow){
		.owner = owner, .generation = clothRtArrayBorrow(buffer), .buffer = buffer, .check = clothRtArrayCheckBorrow, .access = access
	};
	return (uint64_t)(uintptr_t)record;
}

void clothRtInvalidateArrayBorrows (const void *data) {
	if (!data || !atomic_load_explicit(&count, memory_order_relaxed)) return;
	lockBorrows();
	const size_t size = atomic_load_explicit(&count, memory_order_relaxed);
	const size_t pos  = lowerBound((uintptr_t)data, size);
	if (pos < size && borrows[pos].buffer == (uintptr_t)data) {
		memmove(borrows + pos, borrows + pos + 1, (size - pos - 1) * sizeof(*borrows));
		atomic_store_explicit(&count, size - 1, memory_order_relaxed);
		if (size == 1) {
			free(borrows);
			borrows  = NULL;
			capacity = 0;
		}
	}
	unlockBorrows();
}
