// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/storage/Aggregates.rst
// See Documentation/compiler/driver/Objects.rst

#include <cloth/array.h>
#include <runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(offsetof(ClothArray, length) == sizeof(size_t) && offsetof(ClothArray, capacity) == 2 * sizeof(size_t) &&
                   offsetof(ClothArray, owner) == 3 * sizeof(size_t) && sizeof(ClothArray) == 4 * sizeof(size_t),
               "Cloth rank-one array descriptor requires four native words");

static _Thread_local ClothArrayCleanupFrame *activeCleanup;

void clothRtArrayCheckMutation (const void *descriptor) {
	for (const ClothArrayCleanupFrame *frame = activeCleanup; frame; frame = frame->previous)
		if (frame->descriptor == descriptor) clothRtError("cannot mutate an array during cleanup");
}

void clothRtArrayBeginCleanup (ClothArrayCleanupFrame *frame, const void *descriptor) {
	clothRtArrayCheckMutation(descriptor);
	*frame        = (ClothArrayCleanupFrame){ .descriptor = descriptor, .previous = activeCleanup };
	activeCleanup = frame;
}

void clothRtArrayEndCleanup (ClothArrayCleanupFrame *frame) {
	if (activeCleanup != frame) clothRtError("array cleanup order is invalid");
	activeCleanup = frame->previous;
}

static size_t capacityLimit (const size_t stride, const size_t alignment) {
	// LLVM addresses cells using signed pointer offsets. Allow space to align the first cell within the allocation.
	if (!stride || !alignment || alignment & alignment - 1 || alignment - 1 > (size_t)PTRDIFF_MAX) clothRtArrayCapacityOverflow();
	return ((size_t)PTRDIFF_MAX - (alignment - 1)) / stride;
}

static ClothArray allocateBuffer (const size_t capacity, const size_t stride, const size_t alignment) {
	unsigned char *owner = malloc(capacity * stride + (alignment - 1));
	if (!owner) clothRtArrayAllocationFailed();
	const size_t offset = -(uintptr_t)owner & alignment - 1;
	return (ClothArray){ .data = owner + offset, .capacity = capacity, .owner = owner };
}

static void replace (ClothArray *array, const ClothArray next) {
	clothRtInvalidateArrayBorrows(array->data);
	if (array->owner) free(array->owner);
	*array = next;
}

static ClothArray allocateGrownBuffer (const ClothArray *array, const size_t minimum, const size_t limit, const size_t stride, const size_t alignment) {
	const size_t current  = array->owner ? array->capacity : array->length;
	size_t       capacity = minimum > array->length ? minimum : array->length;
	if (current < capacity && current <= limit / 2 && current * 2 > capacity) capacity = current * 2;
	return allocateBuffer(capacity, stride, alignment);
}

void clothRtArrayClear (ClothArray *array) {
	clothRtArrayCheckMutation(array);
	clothRtInvalidateArrayBorrows(array->data);
	if (array->owner)
		array->length = 0;
	else
		*array = (ClothArray){ 0 };
}

void clothRtArrayAssign (ClothArray *array, const void *data, const size_t count, const size_t stride, const size_t alignment) {
	clothRtArrayCheckMutation(array);
	if (count > capacityLimit(stride, alignment)) clothRtArrayCapacityOverflow();
	if (!count) {
		clothRtArrayClear(array);
		return;
	}
	if (array->owner && count <= array->capacity) {
		clothRtInvalidateArrayBorrows(array->data);
		memmove(array->data, data, count * stride);
		array->length = count;
		return;
	}
	ClothArray next = allocateBuffer(count, stride, alignment);
	memcpy(next.data, data, count * stride);
	next.length = count;
	replace(array, next);
}

void clothRtArrayReserve (ClothArray *array, const size_t minimum, const size_t stride, const size_t alignment) {
	clothRtArrayCheckMutation(array);
	const size_t limit = capacityLimit(stride, alignment);
	if (minimum > limit || array->length > limit) clothRtArrayCapacityOverflow();
	if (minimum <= array->capacity && (array->owner || !array->capacity)) return;
	ClothArray next = allocateGrownBuffer(array, minimum, limit, stride, alignment);
	next.length     = array->length;
	if (next.length) memcpy(next.data, array->data, next.length * stride);
	replace(array, next);
}

void clothRtArrayInsert (ClothArray *array, const size_t index, const void *cell, const size_t stride, const size_t alignment) {
	clothRtArrayCheckMutation(array);
	if (index > array->length) clothRtArrayIndexOutOfBounds();
	const size_t limit = capacityLimit(stride, alignment);
	if (array->length >= limit) clothRtArrayCapacityOverflow();
	const size_t length = array->length + 1;
	const size_t prefix = index * stride;
	const size_t suffix = (array->length - index) * stride;
	if (array->owner && length <= array->capacity) {
		unsigned char *at = array->data + prefix;
		if (suffix) {
			clothRtInvalidateArrayBorrows(array->data);
			// A source cell in the shifted suffix will be one slot farther along after the move.
			if ((uintptr_t)cell - (uintptr_t)at < suffix) cell = (const unsigned char *)cell + stride;
			memmove(at + stride, at, suffix);
		}
		memmove(at, cell, stride);
		array->length = length;
		return;
	}
	ClothArray next = allocateGrownBuffer(array, length, limit, stride, alignment);
	// Keep the previous allocation alive until all three pieces have been copied.
	if (prefix) memcpy(next.data, array->data, prefix);
	memcpy(next.data + prefix, cell, stride);
	if (suffix) memcpy(next.data + prefix + stride, array->data + prefix, suffix);
	next.length = length;
	replace(array, next);
}

void clothRtArrayAppend (ClothArray *array, const void *cell, const size_t stride, const size_t alignment) {
	clothRtArrayInsert(array, array->length, cell, stride, alignment);
}

void clothRtArrayRemoveAt (ClothArray *array, const size_t index, void *removed, const size_t stride, const size_t alignment) {
	clothRtArrayCheckMutation(array);
	if (index >= array->length) clothRtArrayIndexOutOfBounds();
	if (array->length > capacityLimit(stride, alignment)) clothRtArrayCapacityOverflow();
	if (!array->owner) clothRtArrayReserve(array, array->length, stride, alignment);
	clothRtInvalidateArrayBorrows(array->data);
	unsigned char *at = array->data + index * stride;
	memcpy(removed, at, stride);
	const size_t suffix = (array->length - index - 1) * stride;
	if (suffix) memmove(at, at + stride, suffix);
	--array->length;
}

void clothRtArrayRelease (ClothArray *array) {
	clothRtArrayCheckMutation(array);
	replace(array, (ClothArray){ 0 });
}

void clothRtCellsClear (ClothArray *array, const ClothCellOperations *cells) {
	clothRtArrayCheckMutation(array);
	if (!array->owner || !array->length) {
		clothRtArrayClear(array);
		return;
	}
	if (array->length > capacityLimit(cells->stride, cells->alignment)) clothRtArrayCapacityOverflow();
	ClothArrayCleanupFrame frame;
	clothRtArrayBeginCleanup(&frame, array);
	const ClothArray old = *array;
	// A callback sees an empty array and every borrow of the old cells has expired.
	array->length = 0;
	clothRtInvalidateArrayBorrows(old.data);
	for (size_t i = 0; i < old.length; ++i) cells->dispose(old.data + i * cells->stride);
	clothRtArrayEndCleanup(&frame);
}

void clothRtCellsRelease (ClothArray *array, const ClothCellOperations *cells) {
	clothRtArrayCheckMutation(array);
	clothRtCellsClear(array, cells);
	clothRtArrayRelease(array);
}

void clothRtCellsAssign (ClothArray *array, const void *data, size_t count, const ClothCellOperations *cells) {
	clothRtArrayCheckMutation(array);
	if (!count) {
		clothRtCellsClear(array, cells);
		return;
	}
	// The input can refer to the destination or to one of its subobjects.
	ClothArray copy = { 0 };
	clothRtArrayReserve(&copy, count, cells->stride, cells->alignment);
	const unsigned char *source = data;
	for (size_t i = 0; i < count; ++i) cells->copy(copy.data + i * cells->stride, source + i * cells->stride);
	copy.length = count;
	clothRtCellsRelease(array, cells);
	*array = copy;
}

void *clothRtCellBacking (void **owner, size_t bytes, size_t alignment) {
	const size_t stride = bytes ? bytes : 1;
	if (!capacityLimit(stride, alignment)) clothRtArrayCapacityOverflow();
	const ClothArray buffer = allocateBuffer(1, stride, alignment);
	*owner                  = buffer.owner;
	return buffer.data;
}

void clothRtCellFree (void *owner) {
	free(owner);
}
