// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/array.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>

struct Matrix {
	unsigned char *data;
	size_t         length, extent, known, capacity;
	void          *owner;
};

_Static_assert(sizeof(struct Matrix) == sizeof(ClothArray) + 2 * sizeof(size_t), "rank-two descriptor layout");

static ClothArray rankOne, other;
static struct Matrix matrix;
static const char *mode;
static unsigned seen[4];
static uint64_t borrowedGeneration;
static uintptr_t borrowedBuffer;
static const ClothRowLayout layout;

static void copyCell (void *destination, const void *source) {
	*(int *)destination = *(const int *)source;
}

static void disposeCell (void *cell);
static const ClothCellOperations cells = { sizeof(int), _Alignof(int), copyCell, disposeCell };
static const ClothRowLayout layout = { .rank = 2, .stride = sizeof(int), .alignment = _Alignof(int), .cells = &cells };

static void disposeCell (void *cell) {
	const int value = *(int *)cell;
	assert(value > 0 && value < 4);
	++seen[value];
	if (!strcmp(mode, "nested") && value == 1) {
		assert(rankOne.length == 0);
		clothRtCellsClear(&other, &cells);
	} else if (!strcmp(mode, "recursive")) {
		clothRtCellsClear(&rankOne, &cells);
	} else if (!strcmp(mode, "append")) {
		clothRtArrayAppend(&rankOne, cell, sizeof(int), _Alignof(int));
	} else if (!strcmp(mode, "stale")) {
		clothRtArrayCheckBorrow(borrowedBuffer, borrowedGeneration);
	} else if (!strcmp(mode, "row-stale")) {
		clothRtArrayCheckBorrow(borrowedBuffer, borrowedGeneration);
	} else if (!strcmp(mode, "row-recursive")) {
		clothRtRowsClearLayout(&matrix, &layout);
	} else if (!strcmp(mode, "row-set")) {
		const size_t index = 0;
		ClothArray empty = { 0 };
		clothRtRowsSetLayout(&matrix, &index, 1, &empty, &layout);
	} else if (!strcmp(mode, "row-clear") || !strcmp(mode, "row-release") || (!strcmp(mode, "row-replace") && value == 1)) {
		assert(matrix.length == 0);
	}
}

static void makeLeaf (ClothArray *leaf, int value) {
	clothRtArrayAssign(leaf, &value, 1, sizeof(value), _Alignof(int));
}

static void addRow (struct Matrix *target, int value) {
	ClothArray leaf = { 0 };
	makeLeaf(&leaf, value);
	clothRtRowsInsertLayout(target, target->length, &leaf, &layout);
	clothRtArrayRelease(&leaf);
}

int main (int argc, char **argv) {
	if (argc != 2) return 2;
	mode = argv[1];
	if (!strncmp(mode, "row-", 4)) {
		addRow(&matrix, 1);
		if (!strcmp(mode, "row-stale")) {
			borrowedBuffer = (uintptr_t)matrix.data;
			borrowedGeneration = clothRtArrayBorrow(borrowedBuffer);
		}
		if (!strcmp(mode, "row-replace")) {
			struct Matrix replacement = { 0 };
			addRow(&replacement, 2);
			clothRtRowsAssignLayout(&matrix, &replacement, &layout);
			assert(matrix.length == 1 && ((ClothArray *)matrix.data)->length == 1);
			clothRtRowsReleaseLayout(&replacement, &layout);
			clothRtRowsReleaseLayout(&matrix, &layout);
			assert(seen[1] == 1 && seen[2] == 2);
		} else if (!strcmp(mode, "row-release")) {
			clothRtRowsReleaseLayout(&matrix, &layout);
			assert(matrix.length == 0 && matrix.owner == NULL && seen[1] == 1);
		} else {
			clothRtRowsClearLayout(&matrix, &layout);
			assert(matrix.length == 0 && seen[1] == 1);
			clothRtRowsReleaseLayout(&matrix, &layout);
		}
		return 42;
	}
	makeLeaf(&rankOne, 1);
	if (!strcmp(mode, "nested")) makeLeaf(&other, 2);
	if (!strcmp(mode, "stale")) {
		borrowedBuffer = (uintptr_t)rankOne.data;
		borrowedGeneration = clothRtArrayBorrow(borrowedBuffer);
	}
	if (!strcmp(mode, "replace")) {
		int replacement = 3;
		clothRtCellsAssign(&rankOne, &replacement, 1, &cells);
		assert(rankOne.length == 1 && *(int *)rankOne.data == 3 && seen[1] == 1);
	} else if (!strcmp(mode, "release")) {
		clothRtCellsRelease(&rankOne, &cells);
		assert(rankOne.length == 0 && rankOne.owner == NULL && seen[1] == 1);
	} else {
		clothRtCellsClear(&rankOne, &cells);
		assert(rankOne.length == 0 && seen[1] == 1);
	}
	clothRtCellsRelease(&rankOne, &cells);
	assert(seen[1] == 1 && seen[2] == (!strcmp(mode, "nested") ? 1u : 0u));
	if (!strcmp(mode, "replace")) assert(seen[3] == 1);
	return 42;
}
