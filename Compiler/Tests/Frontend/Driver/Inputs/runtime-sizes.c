// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/array.h>
#include <cloth/object.h>
#include <cloth/text.h>
#include <runtime.h>

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Match the rank-two descriptor's extents between length and capacity.
struct RowTwo {
	unsigned char *data;
	size_t         length;
	size_t         extent;
	size_t         known;
	size_t         capacity;
	void          *owner;
};

_Static_assert(sizeof(struct RowTwo) == sizeof(ClothArray) + 2 * sizeof(size_t), "rank-two layout");

static unsigned char cell;
static int           disposed;

static void disposeCell (void *value) {
	(void)value;
	++disposed;
}

static uint64_t checkObjectCleanup (void) {
	uint64_t       owner  = 0;
	const uint64_t handle = clothRtObjectCreate(64, 64, NULL, NULL, disposeCell);
	clothRtObjectBind(&owner, handle, 1);
	assert(owner == handle && owner);
	assert(((uintptr_t)clothRtObjectData(owner, 0) & 63) == 0);
	clothRtObjectCleanup(&owner, 0);
	assert(!owner && disposed == 1);
	clothRtObjectCleanup(&owner, 0);
	assert(disposed == 1);
	return handle;
}

int main (int argc, char **argv) {
	if (argc != 2) return 2;
	const char *mode = argv[1];
	ClothArray forged = { .data = &cell, .length = SIZE_MAX, .capacity = SIZE_MAX, .owner = &cell };
	if (!strcmp(mode, "remove-overflow")) {
		clothRtArrayRemoveAt(&forged, 0, &cell, 2, 1);
	} else if (!strcmp(mode, "dispose-overflow")) {
		const ClothCellOperations cells = { .stride = 2, .alignment = 1, .dispose = disposeCell };
		clothRtCellsClear(&forged, &cells);
	} else if (!strcmp(mode, "rank-overflow")) {
		struct RowTwo row = { 0 };
		const ClothRowLayout layout = { .rank = SIZE_MAX };
		clothRtRowsReserveLayout(&row, 1, &layout);
	} else if (!strcmp(mode, "row-index-overflow")) {
		struct RowTwo row = { .data = &cell, .length = SIZE_MAX, .capacity = SIZE_MAX, .owner = &cell };
		const ClothRowLayout layout = { .rank = 2 };
		const size_t index = 0;
		const ClothArray child = { 0 };
		clothRtRowsSetLayout(&row, &index, 1, &child, &layout);
	} else if (!strcmp(mode, "flat-overflow")) {
		struct RowTwo row = { 0 };
		const struct RowTwo shape = { .length = 1, .extent = SIZE_MAX, .known = 1 };
		const uint8_t dimensions[] = { ClothRowTagged, 0 };
		const ClothRowLayout layout = { .rank = 2, .stride = 1, .alignment = 1, .dimensions = dimensions };
		const ClothCellValueLayout values = { .stride = 1, .alignment = 8 };
		clothRtRowsFromValues(&row, &cell, &shape, &values, &layout);
	} else if (!strcmp(mode, "shift-overflow")) {
		clothRtObjectShift(&forged, NULL, 0, 0, 2, NULL, 0, 0);
	} else if (!strcmp(mode, "shift-index")) {
		ClothArray empty = { 0 };
		clothRtObjectShift(&empty, NULL, 0, SIZE_MAX, 2, &cell, 0, 0);
	} else if (!strcmp(mode, "class-overflow")) {
		clothRtObjectCreate((size_t)PTRDIFF_MAX, 64, NULL, NULL, NULL);
	} else if (!strcmp(mode, "stale-borrow")) {
		clothRtObjectCheckBorrow(checkObjectCleanup(), ClothBorrowOrdinary);
	} else if (!strcmp(mode, "integer-width-zero")) {
		ClothText result;
		clothRtTextInteger(&result, &cell, 0, 0, 10);
	} else if (!strcmp(mode, "integer-width-overflow")) {
		ClothText result;
		clothRtTextInteger(&result, &cell, UINT32_MAX, 0, 10);
	} else if (!strcmp(mode, "integer-count-overflow")) {
		clothRtIntegerZeros(&cell, UINT32_MAX, 1);
	} else if (!strcmp(mode, "integer-scratch-overflow")) {
		uint32_t words[1] = { 1 };
		clothRtMulWords(words, words, words, UINT32_MAX);
	} else if (!strcmp(mode, "array-alignment")) {
		ClothArray array = { 0 };
		clothRtArrayReserve(&array, 1, 4, 3);
	} else if (!strcmp(mode, "valid")) {
		unsigned char bytes[64] = { 42 };
		ClothArray array = { 0 };
		clothRtArrayReserve(&array, 2, sizeof(bytes), 64);
		assert(((uintptr_t)array.data & 63) == 0);
		clothRtArrayAppend(&array, bytes, sizeof(bytes), 64);
		assert(array.length == 1 && array.data[0] == 42);
		unsigned char removed[64];
		clothRtArrayRemoveAt(&array, 0, removed, sizeof(bytes), 64);
		assert(removed[0] == 42 && array.length == 0);
		clothRtArrayRelease(&array);
		struct RowTwo row = { 0 };
		const ClothRowLayout layout = { .rank = 2 };
		clothRtRowsReserveLayout(&row, 2, &layout);
		assert(row.capacity >= 2);
		clothRtRowsReleaseLayout(&row, &layout);
		checkObjectCleanup();
		const uint8_t bits[] = { 42, 0 };
		assert(clothRtIntegerZeros(bits, 9, 0) == 1 && clothRtIntegerZeros(bits, 9, 1) == 3);
		uint32_t product = 0, left = 3, right = 7;
		clothRtMulWords(&product, &left, &right, 1);
		assert(product == 21);
		ClothText result;
		clothRtTextInteger(&result, bits, 9, 0, 10);
		assert(result.length == 2 && !memcmp(result.data, "42", 2));
		clothTextRelease(&result);
		return 0;
	}
	return 3;
}
