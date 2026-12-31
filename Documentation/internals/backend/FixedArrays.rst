.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Fixed-size array storage
========================

A fixed array field has two LLVM representations. An SSA struct value holds
the cells inline. A mutable struct slot uses the checked field offsets and a
descriptor pointing to a buffer allocated for that slot. ``readSlot`` takes a
value snapshot and ``writeSlot`` writes the cells into the destination's
buffer.

Whole-struct assignment therefore preserves a cell address already captured
for an indexed write or a scalar borrow from a local struct. See `aggregate
loads and stores
<../../../Compiler/Backend/src/lowering/storage/aggregates.co>`_, `array
storage <../../compiler/storage/Aggregates.rst#array-storage>`_, and the
`linked field tests
<../../../Compiler/Tests/Frontend/Driver/fixed-array-fields.test>`_.

A nullable fixed-size array field has a presence byte for its current
value and a separate shape witness in the enclosing struct. Clearing
the field preserves the last known dimensions. Whole-struct copies
carry that history along with the current fields. A presence proof
lets an indexed write address the destination's backing buffer directly.
See `array storage <../../compiler/storage/Aggregates.rst#array-storage>`_ for the
placement of the witness and the distinction between an absent field
and a present array with an empty dimension.

Default values and fills
------------------------

The `array literal checker
<../../../Compiler/Frontend/src/semantic/expressions/arrays.co>`_ records
the full extent in the result type. Only the expressions written in the
source appear as children of the literal. A repetition has one child.
A remainder fill has a prefix followed by the shared expression.

`Fill lowering <../../../Compiler/Backend/src/lowering/arrays/fill.co>`_
captures the prefix and the shared value before writing any cells. A
fill can therefore read the old contents of its destination. A small
zero-filled buffer uses a single aggregate store, as checked by the
`freestanding buffer test
<../../../Compiler/Tests/Frontend/Driver/array-initialization-freestanding.co>`_.

For large fixed locals with plain cells, counted loops write into the
existing slot. This prevents LLVM from expanding a large aggregate copy
into thousands of scalar operations. Nested repeats can share one
captured row across loop iterations. The `large buffer test
<../../../Compiler/Tests/Frontend/Driver/array-fill-large.co>`_ checks
object generation, read order and independent rows.

Addressing elements
-------------------

A fixed array's addressable buffer uses LLVM's target size and alignment. A
struct element occupies its storage stride there, including its array field
descriptors. In the SSA value, that same element holds the field cells
inline.

When the representations differ, ``copyBuffer`` traverses the dimensions with
counted loops and loads or stores each element's fields. A zero extent skips
the element traversal. Initialization allocates a buffer for each nested array
field and uses the surrounding indices to give each struct element its own
cells. See the `buffer copy implementation
<../../../Compiler/Backend/src/lowering/arrays/storage.co>`_ and `array of
structs tests
<../../../Compiler/Tests/Frontend/Driver/array-of-structs.test>`_.

For ``rows[r][c]``, `readIndex
<../../../Compiler/Backend/src/lowering/arrays/access.co>`_
checks ``r`` against the row count before evaluating ``c`` and checking it
against the column count. A read from an immutable local can address
the element directly. If a subscript can
reassign a mutable local, lowering captures the receiver's value before
evaluating that subscript. The `rectangular array driver test
<../../../Compiler/Tests/Frontend/Driver/rectangular-array.test>`_ exercises both
evaluation order and bounds failures.

Nullable rows
-------------

For a nullable fixed-size array, both the physical slot and the SSA
value carry a presence flag alongside their respective buffers. Whole-local
assignment copies the presence byte and the cells. When the frontend
proves the local present, lowering projects the payload to locate
the buffer for an indexed read or write. For iteration and structural
comparison, the `buffer helpers
<../../../Compiler/Backend/src/lowering/arrays/buffers.co>`_ keep the
presence flag alongside the borrowed or captured cells. The `nullable array driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-fixed-array.test>`_ covers
copying, clearing the source during iteration, and indexed side effects.

When the element is a nullable fixed-size row, the addressable element
contains a tagged descriptor. Its SSA value contains a tag and inline
cells. Indexed reads and writes select the row descriptor. Loading the row captures its cells, and storing it copies them
into the selected destination row's backing buffer. For the slot stride
and fixed shape table, see `array storage
<../../compiler/storage/Aggregates.rst#array-storage>`_.

Indexed writes
--------------

For a built-in write such as ``cells[i] = value`` on a fixed-size array,
`destination selection
<../../../Compiler/Backend/src/lowering/arrays/place.co>`_ locates the buffer
and owner. The `indexing helpers
<../../../Compiler/Backend/src/lowering/arrays/indices.co>`_ check the full
subscript before converting it to a target-sized offset. A compound update
reads the cell before evaluating the right-hand side.

A fixed-size local keeps its address across reassignment. For a fixed-size
field inside a growable array element, the selection carries a reload
operation. Before the store, it uses the saved indices to find the cell in the
current buffer and checks that the growable element still exists. See `address
selection <../../../Compiler/Backend/src/lowering/arrays/place.co>`_,
`assignment lowering
<../../../Compiler/Backend/src/lowering/assignments/single.co>`_, the `buffer
replacement test
<../../../Compiler/Tests/Frontend/Driver/growable-struct-cells.test>`_, and
the `nested assignment test
<../../../Compiler/Tests/Frontend/Driver/rectangular-array-write.test>`_.

`Backend <index.rst>`__
