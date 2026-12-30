.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Aggregate storage layout
========================

To find a field or an array element in memory, account for the padding that
aligns each value. The examples here use 32-bit and 64-bit x86 targets.

Struct fields
-------------

Fields appear in declaration order. Each begins at the next offset that
meets its alignment. The struct's size is rounded up to a multiple of
its largest field alignment. For fields of types ``int<8>``, ``int<12>``,
and ``int<8>``, the offsets are 0, 2, and 4. The struct occupies 6 bytes.

A nested struct is stored inline. In ``Sample``, the ``Inner`` field
occupies 4 bytes with 2-byte alignment and starts at byte 2. The offsets
below are measured from the beginning of ``Sample``. See the
`nested struct declaration <../../../Compiler/Tests/Frontend/Driver/Inputs/nested-struct.co>`_.

.. list-table::
   :header-rows: 1

   * - Field
     - Type
     - Byte offset
   * - ``tagged``
     - ``bool``
     - 0
   * - ``inner.ready``
     - ``bool``
     - 2
   * - ``inner.value``
     - ``int<12>``
     - 4

``Sample`` occupies 6 bytes with 2-byte alignment.

A numeric range field stores the start, end, and one-byte end-inclusion
flag inline. In a ``Range<int<12>>`` field these start at offsets 0, 2,
and 4 within the field. Its size is 6 bytes with 2-byte alignment.
In a ``Range<int<12>>?`` field, a separate presence byte occupies
offset 0 and the range starts at offset 2, giving a total of 8 bytes.

Enum tags and nullable values
-----------------------------

An enum value stores a four-byte tag. A payload field read uses that
tag to select the field value for the case. A nullable value stores a
one-byte presence flag at offset zero, followed by padding as needed
for the payload's normal alignment. In a nullable enum, the presence
byte distinguishes an absent value from the first case, whose tag is zero.

When a payload field uses a growable array literal, its table holds
initializers indexed by case tag. Each read calls the selected initializer
and takes ownership of the returned value, including array buffers nested
in struct fields. Cases that share a default reuse its initializer. See
the `enum payload lowering <../../../Compiler/Backend/src/lowering/enum_value.co>`_.

.. list-table::
   :header-rows: 1

   * - Type
     - Payload offset in bytes
     - Total size in bytes
   * - ``bool?``
     - 1
     - 2
   * - ``int?``, ``float?``, ``char?``
     - 4
     - 8
   * - Nullable enum
     - 4
     - 8

A ``bool`` occupies one byte. A ``char`` uses four bytes to store a
Unicode scalar value, including U+0000. A nullable character keeps all
four payload bytes. For the source rules, see `Nullable values <../../language/types/Nullable.rst>`_.

Array storage
-------------

A fixed-size local can hold its elements inline. A struct field uses a
descriptor that points to the elements. A growable array also uses a
descriptor so that its buffer can move as the array grows.

For a one-dimensional array field, the descriptor stores the data pointer,
length, capacity and owner. These four words occupy 16 bytes on a 32-bit
target and 32 bytes on a 64-bit target.

Dimensions and rows
~~~~~~~~~~~~~~~~~~~

The data pointer and outer length come first. For each inner dimension the
descriptor stores a count and a flag that says whether the count is known.
Together they take two aligned words. Arrays with nullable rows also carry a
shared shape pointer. Capacity and owner follow the shape fields.

In a fixed ``int<12>[2][0]`` field, both the outer length and capacity are
two. The inner length is known to be zero. Its descriptor occupies 24 bytes on
a 32-bit target and 48 bytes on a 64-bit target. See the `descriptor layout
tests <../../../Compiler/Tests/Frontend/Driver/rectangular-array.test>`_.

In ``int[2]?[2]``, the outer buffer stores two nullable row slots. Each
slot starts with a presence byte, followed by padding and the row's
four-word descriptor. Row slots are 20 bytes apart on a 32-bit target
and 40 bytes apart on a 64-bit target. Each descriptor addresses its
own two integer cells. Clearing a row changes its presence, and assigning
a new pair reuses the slot's backing storage.

In a fixed-size array field, the outer descriptor's shared shape pointer
refers to an immutable table with one count and knownness flag per
dimension. Every fixed extent is known, including zero. Copies can share
that table while each destination retains its own row slots and cells.
See the `nullable row
tests <../../../Compiler/Tests/Frontend/Driver/nullable-array-rows.test>`_.

Copying a struct with array fields
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

An addressable struct local has a separate stack buffer for each
supported fixed-size array field. Its descriptor points to that buffer
and has a null owner. Reading the struct captures its cells by value.
Assignment copies those cells into the destination's existing buffers,
so a selected cell keeps its address across reassignment of the enclosing
struct. The `field copy test
<../../../Compiler/Tests/Frontend/Driver/fixed-array-fields.test>`_ exercises
copies in loops, nested fields, and a nullable parent.

When a struct also contains a growable field, the backend captures the
fixed cells and clones the growable buffers before releasing the
destination's old buffers. It then writes the fixed cells into the
destination's existing backing storage. Cleanup walks the stored fields
using their physical offsets, including any owned buffers in fixed arrays
of structs. Function arguments and results use the inline value layout.
The `mixed field copy test <../../../Compiler/Tests/Frontend/Driver/mixed-array-fields.test>`_
checks both copy independence and allocation balance.

How a nullable field remembers its shape
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

After the declared fields, Cloth stores a hidden copy of the shape of each
nullable array field, in declaration order. This *shape witness* has the
same storage type as the field. Its tag starts at zero. The first present
array establishes the shape, including any known zero lengths. Clearing the
field preserves the witness.

Remembering the shape requires no array allocation. The witness has null
data and owner pointers and zero capacity.

For fixed extents the LLVM value copy carries one extra byte per witness.
That byte records whether a shape has been established. On assignment to
a struct, the backend rebuilds each physical witness from the copied tag
and the declared extents. Replacing the whole struct therefore also
replaces its shape history. See the `nullable field regression
<../../../Compiler/Tests/Frontend/Driver/nullable-fixed-array-fields.test>`_ and
the `witness layout test <../../../Compiler/Tests/Frontend/Driver/nullable-fixed-array-fields.test>`_.

For growable fields the witness carries the last present outer length
and the inner extents, including which extents are known. A struct copy
copies this shape and gives the destination its own array buffers.
Assigning ``null`` to the field preserves the established inner extents.
Assigning a whole struct replaces them with the source's extents. See
the `growable field regression
<../../../Compiler/Tests/Frontend/Driver/nullable-growable-array-fields.test>`_.

Element stride and fixed-size locals
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The element buffer occupies the element count times the allocation size
of one element. For integer elements, see `Integer storage layout <Integers.rst>`_.

In an array of structs, the stride is the size of the stored struct,
including its field descriptors and any shape witnesses. For a ``Row``
with one ``int[2]`` field, consecutive rows start 16 bytes apart on a
32-bit target and 32 bytes apart on a 64-bit target. Each row's
descriptor points to its own eight bytes of integer cells. See the
`array of structs example <../../../Compiler/Tests/Frontend/Driver/Inputs/array-of-structs.co>`_.

A rectangular fixed-size local stores its rows inline. In
``int<12>[2][3]``, each integer occupies two bytes, so the second row
starts at byte 6 and the whole buffer occupies 12 bytes with two-byte
alignment. A fixed row of length zero occupies zero bytes and retains
the alignment of its element type.

A nullable fixed-size array local has a presence byte at offset zero,
followed by padding to the inline buffer's alignment. For ``usize[2]?``,
the buffer begins at byte 4 on a 32-bit target and byte 8 on a 64-bit
target. The local occupies 12 and 24 bytes respectively. An empty buffer
retains its alignment and the local still stores the presence byte.

.. _growable-integer-buffers:
.. _growable-scalar-buffers:

Growable array buffers
----------------------

A one-dimensional growable scalar local stores a four-word descriptor
with a data pointer, current length, capacity, and allocation owner.
Length and capacity count elements. The data pointer satisfies the
element alignment, and the owner points to the allocation the runtime
must free. A fresh empty descriptor has all four words zero. An empty
array with reserved storage can have a nonzero capacity.

An exact move from an unaliased local can transfer all four words,
including spare capacity. The compiler clears the source descriptor
and releases any buffer the destination previously owned. If a saved
address still needs the source storage, the destination gets a separate
buffer. Moving a flat array out of a field invalidates references to
its old elements before the replacement is installed. The `allocation
test <../../../Compiler/Tests/Frontend/Driver/Inputs/move-buffer-counts.co>`_
counts both live buffers and allocations between moves.

Struct elements
~~~~~~~~~~~~~~~

In a growable array of structs, each live cell uses the checked struct
layout. For structs with array fields, the compiler supplies functions to
copy and dispose of each cell. A copy has its own storage for fixed-size
fields and independent buffers for growable fields. A nullable field keeps
its shape witness. Reserving capacity or shifting cells moves their existing
owners.

Clearing or releasing the array disposes of each live cell. Removing a cell
transfers its value to the caller, where it survives a later ``clear()``. See
the `struct cell regression
<../../../Compiler/Tests/Frontend/Driver/growable-struct-cells.test>`_.

Before running any cell disposer, the runtime sets the visible length to
zero and invalidates element borrows. A thread-local cleanup frame rejects
mutations of that descriptor until the old cells are gone. The same order
applies when releasing rows or replacing the outer buffer of a rectangular
array.

Rectangular buffers
~~~~~~~~~~~~~~~~~~~

Each outer cell in a rectangular growable array holds a row descriptor. Each
row owns its child buffer. The outer descriptor records which inner lengths
are known, including zero. Clearing the outer array releases the rows and
retains those lengths for later insertions. A copy allocates independent
buffers all the way down to the leaf cells.

In a fixed-size matrix value, a struct carries its fixed array fields inline.
Converting to a growable matrix allocates storage for those fields in each
cell. Converting back copies the fields into the inline value. Each side uses
its own cell stride and alignment. See the `row runtime
<../../../Compiler/Runtime/src/array_rows.c>`_.

A nullable row slot holds a presence byte followed by its aligned
descriptor. Only present rows own child buffers or contribute their
length to the enclosing shape. Growable descriptors store known extents
inline and leave the shared shape pointer null. When a nested write
establishes an extent, the enclosing array and its present sibling rows
inherit it. See the `growable nullable row tests
<../../../Compiler/Tests/Frontend/Driver/growable-nullable-rows.test>`_.

Scalar and nullable cells
~~~~~~~~~~~~~~~~~~~~~~~~~

The byte stride is the checked allocation size of one element. A boolean
uses one byte, and a character uses four bytes for its Unicode scalar
value. The strides of 16-, 32-, and 64-bit floats are two, four, and
eight bytes respectively. Other floats use the `integer storage layout
<Integers.rst>`_ at their effective width. On x86, the strides for
``float<4>``, ``float<14>``, and ``float<873>`` are 1, 2, and 112 bytes.
Each buffer uses the element alignment for the selected target.

Nullable cells store the presence byte, alignment padding, and payload
together. The element stride includes all three. Enum cells hold the
case tag, and numeric range cells hold both endpoints and the end
inclusion flag. The `nullable cell tests
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-cell-values.co>`_
exercise these layouts across insertion, removal, and copying.

Object handles
~~~~~~~~~~~~~~

A class or interface reference occupies eight bytes on both pointer
widths. Array assignment copies that handle into each destination cell.
The object registry records the address of the owning cell. An array
element or struct field needs no additional storage for ownership.
See `Arrays and struct fields
<../../language/ownership/AggregateOwnership.rst#arrays-and-struct-fields>`_.

The low 32 bits identify a registry slot and the high 32 bits identify
its generation. Deletion advances the generation before the slot can be
reused. The `object runtime <../../../Compiler/Runtime/src/object.c>`_ retires a
slot when its generation reaches the limit. Zero denotes an absent
handle at the runtime boundary.

Allocation limits and buffer growth
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Before calculating an allocation size or a cell address, the compiler checks
each nested field and fixed array against the target's signed pointer range.
A size that fits the compiler host might otherwise be truncated on a 32-bit
target. The runtime checks that capacity times stride, plus padding for data
alignment, fits ``PTRDIFF_MAX``. It also checks row descriptor sizes, flat row
strides and offsets before indexing, copying or disposing of cells.

If capacity is available, inserting a cell shifts later elements right. When
the buffer must grow, the runtime copies the prefix, inserted cell and
suffix into their final positions in the new buffer. Removal copies the
selected cell into the caller's output slot before shifting later elements
left.

A growable local keeps its allocation and capacity across removals and
``clear()``, even at length zero. Releasing the descriptor frees its owner and
clears all four words. See the `array runtime
<../../../Compiler/Runtime/src/array.c>`_, the `size boundary tests
<../../../Compiler/Tests/Frontend/Driver/runtime-sizes.test>`_ and `integer
storage layout <Integers.rst>`_.

The `storage layout implementation <../../../Compiler/Backend/src/lowered_module.co>`_
calculates field offsets and array storage sizes. The `layout tests
<../../../Compiler/Tests/Frontend/Driver/fixed-array-fields.test>`_ include an
array field on both target widths.

`Storage layout <index.rst>`__
