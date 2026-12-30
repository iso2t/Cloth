.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Native arrays, ranges and loops
===============================

Array dimensions and element types determine which storage the
compiler uses. See `array storage <../storage/Aggregates.rst#array-storage>`__
for the layout and `array types <../../language/arrays/index.rst>`__
for the source rules.

Fixed-size arrays
-----------------

In a rectangular ``int[2][3]`` array, ``rows[1][2] = 7`` writes the last cell.
The compiler checks the row index first, then the column index. See `rank and
extents <../../language/arrays/Multidimensional.rst>`_ for dimension order and
`indexing and updates <../../language/expressions/Indexing.rst>`_ for
evaluation order.

Copying a struct with a fixed-size array field copies its cells. In the
`field copy example <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-fields.co>`_,
changing a cell in the original leaves the copy intact. A field declared
as ``int[2]? cells`` can also be cleared with ``sample.cells = null``.
An earlier copy keeps both its presence and its cells. The
`enum payload example <../../../Compiler/Tests/Frontend/Driver/Inputs/enum-aggregate-copy.co>`_
shows this with a struct read from an enum case.

A fixed-size array can hold structs that have fixed-size array fields,
including nullable fields. You can replace a whole struct, write a single cell
such as ``rows[i].cells[j]`` or iterate over the structs by value. The `array
of structs example
<../../../Compiler/Tests/Frontend/Driver/Inputs/array-of-structs.co>`_
replaces a whole row and reads the original cells from a saved copy.

Fixed-size arrays support ``==`` and ``!=`` across one or more dimensions.
For example, a two-by-three integer array compares unequal to a three-by-two
array holding the same six values. Supported cell types are integers,
booleans, characters, floats, numeric ranges, enums and structs. Struct
cells use an applicable ``==`` or compare their stored fields. Cells can be
nullable, as in ``int?[2][3]``, ``Range<int>?[3]`` and the ``Point?[2]`` rows
in the `struct equality example <../../../Compiler/Tests/Frontend/Driver/struct-default-equality.co>`_.
See `array equality
<../../language/operators/Equality.rst#array-equality>`_ for comparison
rules and `arrays <../../language/arrays/index.rst>`_ for copying, indexing,
and updates.

A nullable array such as ``int[2]? pair = null`` can be absent even when its
length is fixed. Test it with ``== null`` or ``!= null``, or supply a default
with ``pair ?: [0, 0]``. Two absent arrays compare equal. Two present arrays
compare by shape and cells. See `nullable arrays
<../../language/arrays/Nullable.rst>`_.

Rows can also be nullable. You can copy, replace or clear individual rows
and iterate with a nullable row binding. In the `nullable row example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-array-rows.co>`_,
clearing a row leaves the saved copy of that row present.

Growable array locals
---------------------

A one-dimensional growable array can hold integers, floats, ``bool``,
``char``, ``typeinfo``, enums, ``std::Range<T>``, class references or
functions. Each of these types can be nullable. The `nullable cell example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-cells.co>`_
inserts 42 between ``null`` and zero, then removes it. The compiler supports
every `floating-point width <../../language/types/FloatingPoint.rst>`_ and
integer width, including the target-sized integers ``isize`` and ``usize``.

The `typeinfo array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-scalar-array-values.co>`_
appends ``int<42>::type`` and copies the array. After the original element
is replaced, ``saved[1]::width`` still returns 42.

The `callback array example <../../../Compiler/Tests/Frontend/Driver/growable-function-arrays.co>`_
stores named functions with matching signatures. It calls a saved element after
replacing the original and passes callbacks to a generic variadic function.

One-dimensional and rectangular growable arrays can also hold structs
with fixed-size or growable array fields, including nullable fields.
Copying the array copies those fields recursively. The `struct cell example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-struct-cells.co>`_
converts a ``Row[][]`` to a fixed-size matrix and updates the original.
The fixed-size copy retains its field values.

Rectangular locals such as ``int[][]`` and ``int[][2]`` can store rows
with a common inner shape. Copying a matrix gives the destination its
own row buffers. You can update one cell with ``rows[r][c] = value``
or assign a whole row of the established length. The `rectangular array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-rectangular-array.co>`_
also copies a three-dimensional array and grows a matrix from empty rows.

A growable array can hold nullable rows. For example, ``int[]?[]``
accepts both ``null`` and a present empty row. Copying the array preserves
each row's presence and gives every present row its own buffer. See the
`growable nullable row example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-rows.co>`_.

Use ``append``, ``insert``, ``removeAt``, ``clear``, and ``reserve`` on a
mutable local. Read the length with ``::size`` and read or update
individual cells by index. Assignment copies the elements. A growable
array and a fixed-size array with the same element type can compare
equal. See `growable arrays <../../language/arrays/Growable.rst>`_
and `array equality <../../language/operators/Equality.rst#array-equality>`_.

Range membership and comparison
-------------------------------

Native membership (``value : range``) accepts signed and unsigned integers
of every Cloth width, including ``isize`` and ``usize``, and all
floating-point widths. A range can be written inline, stored in a local
or struct field, or passed to a function. Comparing a number and a range
with ``==`` tests membership in either order. See the
`floating-point example <../../../Compiler/Tests/Frontend/Driver/Inputs/float-range-membership.co>`_
and `Ranges and membership
<../../language/operators/Membership.rst>`_.

Use ``==`` and ``!=`` to compare ranges of the same numeric endpoint type,
including nullable ranges. The `float range equality example
<../../../Compiler/Tests/Frontend/Driver/float-range-equality.co>`_ compares
ranges at 16, 32 and 64 bits.

A range with no members can still be present. In the `nullable range example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-integer-range.co>`_,
``missing == null`` is true and ``empty != null`` is also true because
``empty`` holds ``13..13``. Use ``?:`` to supply a fallback when the range is
absent.

Loop sources
------------

A native ``for`` loop can visit an integer or floating-point range, a
fixed-size array with a supported element type or one of the `growable array
locals <Arrays.rst#growable-array-locals>`__. A rectangular array yields a
writable copy of each row. Even clearing the source in the first iteration
leaves the remaining elements available, as in the `growable array traversal
example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-traversal.co>`_.
See `array iteration
<../../language/control-flow/Iteration.rst#array-iteration>`_.

In ``for (int n <- 13..16)`` the counter visits 13, 14 and 15. To repeat that
traversal, save the range as ``def numbers := 13..16;`` and write
``for (int n <- numbers)``. See the `stored range example
<../../../Compiler/Tests/Frontend/Driver/Inputs/stored-integer-range-loop.co>`__.

Floating-point loops support every counter width. For fractional steps and
rounding, see `floating-point ranges
<../../language/control-flow/For.rst#floating-point-ranges>`__.

`Driver <index.rst>`__
