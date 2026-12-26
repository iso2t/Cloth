// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/storage/Aggregates.rst

#include <cloth/array.h>
#include <runtime.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
	size_t  count;
	uint8_t known;
} Extent;

_Static_assert(sizeof(Extent) == 2 * sizeof(size_t), "LLVM array extent layout");

static ClothRowLayout childLayout (ClothRowLayout layout) {
	if (layout.rank < 2) clothRtArrayCapacityOverflow();
	--layout.rank;
	if (layout.dimensions) ++layout.dimensions;
	return layout;
}

// Every offset used with a C or LLVM pointer must fit a signed pointer
// difference. Check the multiplication before forming a cell address.
static size_t checkedSpan (size_t count, size_t stride, size_t prefix) {
	if (prefix > (size_t)PTRDIFF_MAX || (stride && count > ((size_t)PTRDIFF_MAX - prefix) / stride)) clothRtArrayCapacityOverflow();
	return prefix + count * stride;
}

static size_t descriptorSize (ClothRowLayout layout) {
	if (!layout.rank) clothRtArrayCapacityOverflow();
	const bool shared = layout.dimensions && (*layout.dimensions & ClothRowSharedShape);
	return checkedSpan(layout.rank - 1, sizeof(Extent), sizeof(ClothArray) + (shared ? sizeof(void *) : 0));
}

// Nullable slots put the descriptor after a tag padded to the descriptor's alignment.
static size_t rowOffset (ClothRowLayout parent) {
	return parent.dimensions && (*parent.dimensions & ClothRowTagged) ? _Alignof(ClothArray) : 0;
}

static size_t rowStride (ClothRowLayout parent) {
	return checkedSpan(1, descriptorSize(childLayout(parent)), rowOffset(parent));
}

static bool present (const unsigned char *slot, size_t offset) {
	return !offset || slot[0];
}

// The prefix and suffix match the rank-one runtime header. Extents and the
// optional shared-shape pointer lie between them.
static ClothArray header (const void *descriptor, ClothRowLayout layout) {
	const unsigned char *bytes = descriptor;
	ClothArray           array;
	memcpy(&array, bytes, offsetof(ClothArray, capacity));
	memcpy((unsigned char *)&array + offsetof(ClothArray, capacity), bytes + descriptorSize(layout) - 2 * sizeof(size_t), 2 * sizeof(size_t));
	return array;
}

static void storeHeader (void *descriptor, ClothRowLayout layout, ClothArray array) {
	unsigned char *bytes = descriptor;
	memcpy(bytes, &array, offsetof(ClothArray, capacity));
	memcpy(bytes + descriptorSize(layout) - 2 * sizeof(size_t), (const unsigned char *)&array + offsetof(ClothArray, capacity), 2 * sizeof(size_t));
}

static Extent *extents (void *descriptor) {
	return (Extent *)((unsigned char *)descriptor + offsetof(ClothArray, capacity));
}

static const Extent *sourceExtents (const void *descriptor) {
	return (const Extent *)((const unsigned char *)descriptor + offsetof(ClothArray, capacity));
}

// An absent row supplies no extent. A present empty row establishes a known zero.
static bool mergeExtent (Extent *destination, Extent incoming) {
	if (!incoming.known) return false;
	if (destination->known) {
		if (destination->count != incoming.count) clothRtArrayLengthMismatch();
		return false;
	}
	*destination = incoming;
	return true;
}

static bool mergeShape (Extent *destination, const Extent *source, size_t count) {
	bool changed = false;
	for (size_t i = 0; i < count; ++i) changed |= mergeExtent(destination + i, source[i]);
	return changed;
}

static bool mergeRowShape (void *array, const void *row, ClothRowLayout child) {
	Extent *shape = extents(array);
	const bool changed = mergeExtent(shape, (Extent){ .count = header(row, child).length, .known = 1 });
	return mergeShape(shape + 1, sourceExtents(row), child.rank - 1) || changed;
}

static void inheritShape (void *descriptor, const Extent *shape, ClothRowLayout layout);

static void inheritRows (void *descriptor, ClothRowLayout layout, size_t first, size_t count) {
	if (layout.rank <= 2) return;
	const ClothArray array  = header(descriptor, layout);
	const size_t     offset = rowOffset(layout), stride = rowStride(layout);
	checkedSpan(array.length, stride, 0);
	if (first > array.length || count > array.length - first) clothRtArrayIndexOutOfBounds();
	for (size_t i = first; i < first + count; ++i) {
		unsigned char *slot = array.data + i * stride;
		if (present(slot, offset)) inheritShape(slot + offset, sourceExtents(descriptor) + 1, childLayout(layout));
	}
}

static void inheritShape (void *descriptor, const Extent *shape, ClothRowLayout layout) {
	if (mergeShape(extents(descriptor), shape, layout.rank - 1)) inheritRows(descriptor, layout, 0, header(descriptor, layout).length);
}

static void releaseChildren (ClothArray array, ClothRowLayout layout) {
	if (!array.owner) return;
	if (layout.rank == 1) {
		if (layout.cells) clothRtCellsClear(&array, layout.cells);
		return;
	}
	const ClothRowLayout child  = childLayout(layout);
	const size_t         offset = rowOffset(layout), stride = rowStride(layout);
	checkedSpan(array.length, stride, 0);
	for (size_t i = 0; i < array.length; ++i) {
		unsigned char *slot = array.data + i * stride;
		if (present(slot, offset)) clothRtRowsReleaseLayout(slot + offset, &child);
	}
}

void clothRtRowsReleaseLayout (void *descriptor, const ClothRowLayout *layout) {
	ClothArrayCleanupFrame frame;
	clothRtArrayBeginCleanup(&frame, descriptor);
	ClothArray array = header(descriptor, *layout);
	memset(descriptor, 0, descriptorSize(*layout));
	clothRtInvalidateArrayBorrows(array.data);
	releaseChildren(array, *layout);
	clothRtArrayRelease(&array);
	clothRtArrayEndCleanup(&frame);
}

static void assignLeaf (ClothArray *array, const void *source, size_t length, ClothRowLayout layout) {
	if (layout.cells)
		clothRtCellsAssign(array, source, length, layout.cells);
	else
		clothRtArrayAssign(array, source, length, layout.stride, layout.alignment);
}

static ClothArray copyBuffer (const void *source, ClothRowLayout layout) {
	const ClothArray original = header(source, layout);
	ClothArray       copy     = { 0 };
	if (layout.rank == 1) {
		assignLeaf(&copy, original.data, original.length, layout);
		return copy;
	}
	const ClothRowLayout child  = childLayout(layout);
	const size_t         offset = rowOffset(layout), stride = rowStride(layout);
	clothRtArrayAssign(&copy, original.data, original.length, stride, _Alignof(ClothArray));
	for (size_t i = 0; i < copy.length; ++i) {
		unsigned char *row = copy.data + i * stride;
		if (present(row, offset))
			storeHeader(row + offset, child, copyBuffer(original.data + i * stride + offset, child));
		else
			memset(row, 0, stride);
	}
	return copy;
}

void clothRtRowsAssignLayout (void *destination, const void *source, const ClothRowLayout *layout) {
	clothRtArrayCheckMutation(destination);
	if (layout->rank == 1) {
		const ClothArray row = header(source, *layout);
		assignLeaf(destination, row.data, row.length, *layout);
		return;
	}
	mergeShape(extents(destination), sourceExtents(source), layout->rank - 1);
	// Finish reading the source before freeing any possibly aliased destination rows.
	const ClothArray copy     = copyBuffer(source, *layout);
	ClothArray       previous = header(destination, *layout);
	ClothArrayCleanupFrame frame;
	clothRtArrayBeginCleanup(&frame, destination);
	ClothArray empty = previous;
	empty.length = 0;
	storeHeader(destination, *layout, empty);
	clothRtInvalidateArrayBorrows(previous.data);
	releaseChildren(previous, *layout);
	clothRtArrayRelease(&previous);
	storeHeader(destination, *layout, copy);
	inheritRows(destination, *layout, 0, copy.length);
	clothRtArrayEndCleanup(&frame);
}

// A fixed array value carries rows inline. Its tag is padded to the leaf
// alignment, while a tag in a growable buffer is padded to pointer alignment.
static size_t flatElementSize (const Extent *shape, ClothRowLayout layout, const ClothCellValueLayout *values) {
	if (layout.rank == 1) return checkedSpan(1, values->stride, 0);
	const size_t offset = rowOffset(layout) ? values->alignment : 0;
	if (offset && (offset & (offset - 1))) clothRtArrayCapacityOverflow();
	if (!shape->count) return offset;
	const size_t stride = flatElementSize(shape + 1, childLayout(layout), values);
	return checkedSpan(shape->count, stride, offset);
}

static void unpackFlat (void *destination, const unsigned char *source, size_t count, const Extent *shape, ClothRowLayout layout,
                        const ClothCellValueLayout *values) {
	ClothArray array = { 0 };
	if (layout.rank == 1) {
		if (values->store) {
			checkedSpan(count, values->stride, 0);
			clothRtArrayReserve(&array, count, layout.stride, layout.alignment);
			for (size_t i = 0; i < count; ++i) values->store(array.data + i * layout.stride, source + i * values->stride);
			array.length = count;
		} else {
			assignLeaf(&array, source, count, layout);
		}
	} else {
		memcpy(extents(destination), shape, (layout.rank - 1) * sizeof(Extent));
		const ClothRowLayout child  = childLayout(layout);
		const size_t         offset = rowOffset(layout), stride = rowStride(layout);
		const size_t         flatOffset = offset ? values->alignment : 0;
		const size_t         flatStride = count ? flatElementSize(shape, layout, values) : 0;
		if (count) checkedSpan(count, flatStride, 0);
		clothRtArrayReserve(&array, count, stride, _Alignof(ClothArray));
		array.length = count;
		for (size_t i = 0; i < count; ++i) {
			unsigned char *slot = array.data + i * stride;
			memset(slot, 0, stride);
			if (offset) slot[0] = source[0];
			if (present(slot, offset)) unpackFlat(slot + offset, source + flatOffset, shape->count, shape + 1, child, values);
			source += flatStride;
		}
	}
	storeHeader(destination, layout, array);
}

void clothRtRowsFromValues (void *destination, const void *source, const void *shape, const ClothCellValueLayout *values, const ClothRowLayout *layout) {
	clothRtArrayCheckMutation(destination);
	clothRtRowsReleaseLayout(destination, layout);
	unpackFlat(destination, source, header(shape, *layout).length, sourceExtents(shape), *layout, values);
}

void clothRtRowsFromFlatLayout (void *destination, const void *source, const void *shape, const ClothRowLayout *layout) {
	const ClothCellValueLayout values = { .stride = layout->stride, .alignment = layout->alignment };
	clothRtRowsFromValues(destination, source, shape, &values, layout);
}

static void packFlat (unsigned char *destination, const void *source, size_t count, const Extent *shape, ClothRowLayout layout,
                      const ClothCellValueLayout *values) {
	const ClothArray array = header(source, layout);
	if (array.length != count) clothRtArrayLengthMismatch();
	if (layout.rank == 1) {
		checkedSpan(count, values->stride, 0);
		checkedSpan(count, layout.stride, 0);
		if (values->load) {
			for (size_t i = 0; i < count; ++i) values->load(destination + i * values->stride, array.data + i * layout.stride);
		} else if (count) {
			memcpy(destination, array.data, count * layout.stride);
		}
		return;
	}
	for (size_t i = 0; i < layout.rank - 1; ++i) {
		const Extent stored = sourceExtents(source)[i];
		if (stored.known && stored.count != shape[i].count) clothRtArrayLengthMismatch();
	}
	const ClothRowLayout child  = childLayout(layout);
	const size_t         offset = rowOffset(layout), stride = rowStride(layout);
	const size_t         flatOffset = offset ? values->alignment : 0;
	const size_t         flatStride = count ? flatElementSize(shape, layout, values) : 0;
	checkedSpan(count, stride, 0);
	if (count) checkedSpan(count, flatStride, 0);
	for (size_t i = 0; i < count; ++i) {
		const unsigned char *slot = array.data + i * stride;
		if (offset) {
			memset(destination, 0, flatStride);
			destination[0] = slot[0];
		}
		if (present(slot, offset)) packFlat(destination + flatOffset, slot + offset, shape->count, shape + 1, child, values);
		destination += flatStride;
	}
}

void clothRtRowsToValues (void *destination, const void *source, const void *shape, const ClothCellValueLayout *values, const ClothRowLayout *layout) {
	packFlat(destination, source, header(shape, *layout).length, sourceExtents(shape), *layout, values);
}

void clothRtRowsToFlatLayout (void *destination, const void *source, const void *shape, const ClothRowLayout *layout) {
	const ClothCellValueLayout values = { .stride = layout->stride, .alignment = layout->alignment };
	clothRtRowsToValues(destination, source, shape, &values, layout);
}

void clothRtRowsInsertLayout (void *descriptor, size_t index, const void *row, const ClothRowLayout *layout) {
	clothRtArrayCheckMutation(descriptor);
	ClothArray array = header(descriptor, *layout);
	if (index > array.length) clothRtArrayIndexOutOfBounds();
	const ClothRowLayout child  = childLayout(*layout);
	const size_t         offset = rowOffset(*layout), stride = rowStride(*layout);
	checkedSpan(array.length, stride, 0);
	const unsigned char *payload = (const unsigned char *)row + offset;
	const bool           hasRow  = present(row, offset);
	const bool           changed = hasRow && mergeRowShape(descriptor, payload, child);
	const ClothArray     copy    = hasRow ? copyBuffer(payload, child) : (ClothArray){ 0 };
	clothRtArrayInsert(&array, index, row, stride, _Alignof(ClothArray));
	if (hasRow)
		storeHeader(array.data + index * stride + offset, child, copy);
	else
		memset(array.data + index * stride, 0, stride);
	storeHeader(descriptor, *layout, array);
	inheritRows(descriptor, *layout, changed ? 0 : index, changed ? array.length : 1);
}

void clothRtRowsSetLayout (void *descriptor, const size_t *indices, size_t depth, const void *row, const ClothRowLayout *layout) {
	clothRtArrayCheckMutation(descriptor);
	if (!depth || depth >= layout->rank) clothRtArrayIndexOutOfBounds();
	const ClothArray array = header(descriptor, *layout);
	const size_t     index = indices[0];
	if (index >= array.length) clothRtArrayIndexOutOfBounds();
	const ClothRowLayout child  = childLayout(*layout);
	const size_t         offset = rowOffset(*layout), stride = rowStride(*layout);
	checkedSpan(array.length, stride, 0);
	unsigned char       *slot = array.data + index * stride;
	ClothArrayCleanupFrame frame;
	clothRtArrayBeginCleanup(&frame, descriptor);
	if (depth > 1) {
		if (!present(slot, offset)) clothRtArrayIndexOutOfBounds();
		clothRtRowsSetLayout(slot + offset, indices + 1, depth - 1, row, &child);
	} else if (present(row, offset)) {
		clothRtRowsAssignLayout(slot + offset, (const unsigned char *)row + offset, &child);
		if (offset) slot[0] = 1;
	} else {
		if (present(slot, offset)) clothRtRowsReleaseLayout(slot + offset, &child);
		memset(slot, 0, stride);
		clothRtArrayEndCleanup(&frame);
		return;
	}
	const bool changed = mergeRowShape(descriptor, slot + offset, child);
	inheritRows(descriptor, *layout, changed ? 0 : index, changed ? array.length : 1);
	clothRtArrayEndCleanup(&frame);
}

void clothRtRowsRemoveLayout (void *descriptor, size_t index, void *row, const ClothRowLayout *layout) {
	clothRtArrayCheckMutation(descriptor);
	ClothArray array = header(descriptor, *layout);
	clothRtArrayRemoveAt(&array, index, row, rowStride(*layout), _Alignof(ClothArray));
	storeHeader(descriptor, *layout, array);
}

void clothRtRowsReserveLayout (void *descriptor, size_t minimum, const ClothRowLayout *layout) {
	clothRtArrayCheckMutation(descriptor);
	ClothArray array = header(descriptor, *layout);
	clothRtArrayReserve(&array, minimum, rowStride(*layout), _Alignof(ClothArray));
	storeHeader(descriptor, *layout, array);
}

void clothRtRowsClearLayout (void *descriptor, const ClothRowLayout *layout) {
	ClothArrayCleanupFrame frame;
	clothRtArrayBeginCleanup(&frame, descriptor);
	ClothArray array = header(descriptor, *layout);
	ClothArray empty = array;
	empty.length = 0;
	storeHeader(descriptor, *layout, empty);
	clothRtInvalidateArrayBorrows(array.data);
	releaseChildren(array, *layout);
	clothRtArrayClear(&array);
	storeHeader(descriptor, *layout, array);
	clothRtArrayEndCleanup(&frame);
}

// Older objects pass the rank and leaf storage separately and contain only plain rows.
void clothRtRowsReleaseCells (void *descriptor, size_t rank, const ClothCellOperations *cells) {
	clothRtRowsReleaseLayout(descriptor, &(ClothRowLayout){ .rank = rank, .cells = cells });
}

void clothRtRowsAssignCells (void *destination, const void *source, size_t rank, size_t stride, size_t alignment, const ClothCellOperations *cells) {
	clothRtRowsAssignLayout(destination, source, &(ClothRowLayout){ rank, stride, alignment, cells, NULL });
}

void clothRtRowsFromFlatCells (void *destination, const void *source, const void *shape, size_t rank, size_t stride, size_t alignment,
                               const ClothCellOperations *cells) {
	clothRtRowsFromFlatLayout(destination, source, shape, &(ClothRowLayout){ rank, stride, alignment, cells, NULL });
}

void clothRtRowsToFlat (void *destination, const void *source, const void *shape, size_t rank, size_t stride) {
	clothRtRowsToFlatLayout(destination, source, shape, &(ClothRowLayout){ .rank = rank, .stride = stride });
}

void clothRtRowsInsertCells (void *descriptor, size_t index, const void *row, size_t rank, size_t stride, size_t alignment, const ClothCellOperations *cells) {
	clothRtRowsInsertLayout(descriptor, index, row, &(ClothRowLayout){ rank, stride, alignment, cells, NULL });
}

void clothRtRowsSetCells (void *descriptor, size_t index, const void *row, size_t rank, size_t stride, size_t alignment, const ClothCellOperations *cells) {
	clothRtRowsSetLayout(descriptor, &index, 1, row, &(ClothRowLayout){ rank, stride, alignment, cells, NULL });
}

void clothRtRowsRemove (void *descriptor, size_t index, void *row, size_t rank) {
	clothRtRowsRemoveLayout(descriptor, index, row, &(ClothRowLayout){ .rank = rank });
}

void clothRtRowsReserve (void *descriptor, size_t minimum, size_t rank) {
	clothRtRowsReserveLayout(descriptor, minimum, &(ClothRowLayout){ .rank = rank });
}

void clothRtRowsClearCells (void *descriptor, size_t rank, const ClothCellOperations *cells) {
	clothRtRowsClearLayout(descriptor, &(ClothRowLayout){ .rank = rank, .cells = cells });
}

void clothRtRowsAssign (void *destination, const void *source, size_t rank, size_t stride, size_t alignment) {
	clothRtRowsAssignCells(destination, source, rank, stride, alignment, NULL);
}

void clothRtRowsFromFlat (void *destination, const void *source, const void *shape, size_t rank, size_t stride, size_t alignment) {
	clothRtRowsFromFlatCells(destination, source, shape, rank, stride, alignment, NULL);
}

void clothRtRowsInsert (void *descriptor, size_t index, const void *row, size_t rank, size_t stride, size_t alignment) {
	clothRtRowsInsertCells(descriptor, index, row, rank, stride, alignment, NULL);
}

void clothRtRowsSet (void *descriptor, size_t index, const void *row, size_t rank, size_t stride, size_t alignment) {
	clothRtRowsSetCells(descriptor, index, row, rank, stride, alignment, NULL);
}

void clothRtRowsClear (void *descriptor, size_t rank) {
	clothRtRowsClearCells(descriptor, rank, NULL);
}

void clothRtRowsRelease (void *descriptor, size_t rank) {
	clothRtRowsReleaseCells(descriptor, rank, NULL);
}
