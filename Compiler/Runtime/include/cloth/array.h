// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "abi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CLOTH_C_NAME(array) {
	unsigned char *data;
	size_t         length;
	size_t         capacity;
	void          *owner;
} ClothArray;

CLOTH_RT_API(void, clothRtArrayClear, array_clear, ClothArray *array);
CLOTH_RT_API(void, clothRtArrayAssign, array_assign, ClothArray *array, const void *data, size_t count, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtArrayReserve, array_reserve, ClothArray *array, size_t minimum, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtArrayInsert, array_insert, ClothArray *array, size_t index, const void *cell, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtArrayAppend, array_append, ClothArray *array, const void *cell, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtArrayRemoveAt, array_remove_at, ClothArray *array, size_t index, void *removed, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtArrayRelease, array_release, ClothArray *array);
CLOTH_RT_API(uint64_t, clothRtArrayBorrow, array_borrow, uintptr_t buffer);
CLOTH_RT_API(void, clothRtArrayCheckBorrow, array_check_borrow, uintptr_t buffer, uint64_t generation);

// A receiver can borrow through several array buffers and an owning object.
// The caller holds each record until the method and its nested calls return.
typedef struct {
	uint64_t  owner;
	uint64_t  generation;
	uintptr_t buffer;
	void (*check)(uintptr_t, uint64_t);
	uint8_t access;
} ClothArrayReceiverBorrow;

CLOTH_RT_API(uint64_t, clothRtArrayBorrowReceiver, array_borrow_receiver, ClothArrayReceiverBorrow *record, uint64_t owner, uint8_t access, uintptr_t buffer);

typedef struct {
	size_t stride;
	size_t alignment;
	void (*copy)(void *destination, const void *source);
	void (*dispose)(void *cell);
} ClothCellOperations;

CLOTH_RT_API(void, clothRtCellsAssign, cells_assign, ClothArray *array, const void *data, size_t count, const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtCellsClear, cells_clear, ClothArray *array, const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtCellsRelease, cells_release, ClothArray *array, const ClothCellOperations *cells);
CLOTH_RT_API(void *, clothRtCellBacking, cell_backing, void **owner, size_t bytes, size_t alignment);
CLOTH_RT_API(void, clothRtCellFree, cell_free, void *owner);

// One byte per dimension describes the physical row slots. A null dimensions pointer
// denotes an array with plain rows at every level.
enum { ClothRowTagged = 1, ClothRowSharedShape = 2 };

typedef struct {
	size_t                     rank;
	size_t                     stride;
	size_t                     alignment;
	const ClothCellOperations *cells;
	const uint8_t             *dimensions;
} ClothRowLayout;

// A fixed array carries its leaf values inline. The callbacks translate one
// value when its layout differs from an owned cell in a row buffer.
typedef struct {
	size_t stride;
	size_t alignment;
	void (*store)(void *cell, const void *value);
	void (*load)(void *value, const void *cell);
} ClothCellValueLayout;

CLOTH_RT_API(void, clothRtRowsAssignLayout, rows_assign_layout, void *destination, const void *source, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsFromFlatLayout, rows_from_flat_layout, void *destination, const void *source, const void *shape, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsToFlatLayout, rows_to_flat_layout, void *destination, const void *source, const void *shape, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsFromValues, rows_from_values, void *destination, const void *source, const void *shape, const ClothCellValueLayout *values,
             const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsToValues, rows_to_values, void *destination, const void *source, const void *shape, const ClothCellValueLayout *values,
             const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsInsertLayout, rows_insert_layout, void *descriptor, size_t index, const void *row, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsSetLayout, rows_set_layout, void *descriptor, const size_t *indices, size_t depth, const void *row, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsRemoveLayout, rows_remove_layout, void *descriptor, size_t index, void *removed, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsReserveLayout, rows_reserve_layout, void *descriptor, size_t minimum, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsClearLayout, rows_clear_layout, void *descriptor, const ClothRowLayout *layout);
CLOTH_RT_API(void, clothRtRowsReleaseLayout, rows_release_layout, void *descriptor, const ClothRowLayout *layout);

// Rectangular descriptors place the inner extents between length and capacity.
CLOTH_RT_API(void, clothRtRowsAssign, rows_assign, void *destination, const void *source, size_t rank, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtRowsFromFlat, rows_from_flat, void *destination, const void *source, const void *shape, size_t rank, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtRowsToFlat, rows_to_flat, void *destination, const void *source, const void *shape, size_t rank, size_t stride);
CLOTH_RT_API(void, clothRtRowsInsert, rows_insert, void *array, size_t index, const void *row, size_t rank, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtRowsSet, rows_set, void *array, size_t index, const void *row, size_t rank, size_t stride, size_t alignment);
CLOTH_RT_API(void, clothRtRowsRemove, rows_remove, void *array, size_t index, void *row, size_t rank);
CLOTH_RT_API(void, clothRtRowsReserve, rows_reserve, void *array, size_t minimum, size_t rank);
CLOTH_RT_API(void, clothRtRowsClear, rows_clear, void *array, size_t rank);
CLOTH_RT_API(void, clothRtRowsRelease, rows_release, void *array, size_t rank);

// These variants copy and dispose owned leaf values using their Cloth type's cell operations.
CLOTH_RT_API(void, clothRtRowsAssignCells, rows_assign_cells, void *destination, const void *source, size_t rank, size_t stride, size_t alignment,
             const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtRowsFromFlatCells, rows_from_flat_cells, void *destination, const void *source, const void *shape, size_t rank, size_t stride,
             size_t alignment, const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtRowsInsertCells, rows_insert_cells, void *array, size_t index, const void *row, size_t rank, size_t stride, size_t alignment,
             const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtRowsSetCells, rows_set_cells, void *array, size_t index, const void *row, size_t rank, size_t stride, size_t alignment,
             const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtRowsClearCells, rows_clear_cells, void *array, size_t rank, const ClothCellOperations *cells);
CLOTH_RT_API(void, clothRtRowsReleaseCells, rows_release_cells, void *array, size_t rank, const ClothCellOperations *cells);

#ifdef __cplusplus
}
#endif
