.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Arrays
======

Assigning a fixed-size array copies its elements. In this example,
``values[1]`` becomes 42 and ``saved[1]`` still holds 9.

.. code-block:: text

   pub fn<int> main() {
       int<12>[2] values = [7, 9];
       def saved := values;
       values[1] = 42;
       return 1 |saved[1] != 9 || values[0] != 7|;
       return values[1] -> int;
   }

The `guarded return <../statements/ControlFlow.rst#jump-guards>`_ exits
with 1 if ``saved[1]`` or ``values[0]`` changed. Both keep their original
values, so the program returns 42. The ``:=`` makes ``saved`` immutable.
The ``=`` in the declaration of ``values`` allows updates to its elements.
See the `array copy test
<../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-write.co>`_.

When an element is a class reference, copying the array copies the
reference. The corresponding cells refer to the same instance, so
``copy[0] === items[0]`` is true immediately after the copy. Replacing
``items[0]`` with another instance leaves ``copy[0]`` pointing to the
first one. If ``items[0]`` owned that instance, replacement destroys it
and the copied handle becomes stale. See `Arrays and struct fields
<../objects/Ownership.rst#arrays-and-struct-fields>`_ and the `class array copy example
<../../../Compiler/Tests/Frontend/Driver/Inputs/class-array-copy.co>`_.

To keep the original instance alive under a new owner, use
``std::move(items[i])`` for a nullable element or
``std::move(items[i], replacement)`` for a required element. Both keep
the array length and indices unchanged. See `Moving from fields and
array elements <../objects/Ownership.rst#moving-from-fields-and-array-elements>`_.

To transfer an entire fixed-size or growable array, use ``std::move(items)``.
The new owner takes any instances owned by its elements. See
`Moving arrays and structs <../objects/Ownership.rst#moving-arrays-and-structs>`_.

Borrowing fixed-size array elements
-----------------------------------

A scalar cell in a fixed-size local array can supply a reference or
pointer. Each index is evaluated once and checked against its dimension.
Assigning a new array to the local overwrites its cells in place, so an
existing borrow sees the replacement value.

.. code-block:: text

   pub fn<int> main() {
       int[2] items = [1, 2];
       int& first = items[0];
       int[2] copy = items;
       items = [40, 0];
       first += 2;
       return 1 |copy[0] != 1|;
       return items[0];
   }

This returns 42. The copy keeps its original elements. You can also
write ``int* p = &items[i];`` or pass ``items[i]`` directly to an
``int&`` parameter. For an immutable array, use a read-only reference
such as ``int& view := items[i];``, a ``final int&`` parameter, or a
``const int*`` pointer. Each borrow lasts at most as long as the local
array. An array passed by value has its own cells in the callee.

The array local must be non-nullable and eagerly bound. Its cells can
hold numbers, booleans, characters, class handles, and nullable forms
of these types. See the `fixed-array borrow example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/fixed_array_borrows.co>`_.

When a one-dimensional array holds structs, you can borrow a stored
scalar field of a struct. The field stays at the same address when you
replace the row or assign a new array to the local.

.. code-block:: text

   typedef<struct> Row { pub int value; }

   pub fn<int> main() {
       Row[2] rows = [{1}, {9}];
       int& value = rows[0].value;
       Row[2] copy := rows;
       rows[0] = {40};
       value += 2;
       return 1 |copy[0].value != 1|;
       return rows[0].value;
   }

This returns 42. You can also take ``&rows[i].value`` or pass
``rows[i].value`` to a reference parameter. The same rules apply to
nested inline fields such as ``rows[i].left.value``. An immutable array
supplies a read-only borrow. If a replacement can clear a nullable
field, check it again before reading its payload. See the `struct field
borrow example <../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/fixed_struct_field_borrows.co>`_.

Borrowing a multidimensional cell
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Use one subscript per dimension to borrow a scalar from a fixed-size
local such as ``int[2][3] grid``. The local and each intermediate row
must be non-nullable. Cloth checks the row bounds before evaluating
the column index. The borrow keeps its selected coordinates when an
index variable changes.

.. code-block:: text

   pub fn<int> main() {
       int[2][3] grid = [[7, 8, 9], [4, 5, 1]];
       int[2][3] saved := grid;
       int row = 1;
       int col = 2;
       int& cell = grid[row][col];
       row = 0;
       col = 0;
       grid[1] = [4, 5, 20];
       return 1 |cell != 20|;
       grid = [[7, 8, 9], [4, 5, 40]];
       cell += 2;
       return 2 |saved[1][2] != 1 || grid[row][col] != 7|;
       return grid[1][2];
   }

This returns 42. The reference sees both the row replacement and the
whole-matrix replacement. The earlier copy keeps its original cell.
The same rules apply to ``int* p = &grid[row][col];``, a reference
argument such as ``bump(grid[row][col]);``, and higher dimensions such
as ``cube[plane][row][col]``. An immutable local lends a read-only cell.
If the cell holds a nullable value, check the borrowed value again after
a write that could clear it. See the `multidimensional borrow example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/fixed_matrix_borrows.co>`_.

Fixed-size array fields
-----------------------

Copying a struct also copies the elements of its fixed-size array fields.
In the `array field example <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-fields.co>`_,
``sample.cells[1] = 7`` updates the original struct. Its earlier copy
still holds 42 in that cell. Assigning a whole array to the field also
copies its elements. A rectangular field keeps the same row and column
order as an array local.

An eagerly bound struct local can lend a scalar cell of a stored,
non-nullable, one-dimensional fixed-size array field. The borrow stays
with that cell when the field or the entire struct is replaced.

.. code-block:: text

   typedef<struct> Row { pub int[2] cells; }

   pub fn<int> main() {
       Row row = {[1, 9]};
       Row saved := row;
       int i = 0;
       int& cell = row.cells[i];
       row.cells = [20, 9];
       return 2 |cell != 20|;
       row = {[40, 9]};
       cell += 2;
       return 1 |saved.cells[0] != 1|;
       return row.cells[0];
   }

This returns 42. You can also take ``&row.cells[i]`` or pass
``row.cells[i]`` to a reference parameter. The index is evaluated once
and checked against the field's bounds. A borrow lasts at most as long
as the owning local, and an immutable struct supplies a read-only borrow.
If the cell holds a nullable scalar, check its presence again after a
replacement that can clear it. See the `array field borrow example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/fixed_array_field_borrows.co>`_.

A nullable field such as ``int<12>[2][2]? rows`` can hold a two-by-two
array or ``null``. Clearing ``sample.rows`` leaves an earlier struct
copy's cells available. Reassigning a two-by-two array makes the field
present again. A present array of empty rows also survives a copy and
passes a presence check. See the `nullable array field example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-fixed-array-fields.co>`_.

A fixed-size array of structs copies the fields of every element. In the
`array of structs example <../../../Compiler/Tests/Frontend/Driver/Inputs/array-of-structs.co>`_,
``Row[1] saved := rows`` copies the row and its two cells. Replacing
``rows[0]`` makes ``rows[0].cells[1]`` read 7 while
``saved[0].cells[1]`` still reads 42. You can also update a single cell
directly with ``rows[0].cells[1] = 7``. An element bound by a
``for`` loop has its own copy of the cells.

Borrowing a cell in a struct row
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

When both arrays have fixed sizes, ``rows[i].cells[j]`` can lend a
scalar cell from a stored field of the selected row. Cloth evaluates
and bounds-checks ``i`` before evaluating ``j``. On a successful borrow,
each index runs once.

.. code-block:: text

   typedef<struct> Row { pub int[2] cells; }

   pub fn<int> main() {
       Row[2] rows = [{[7, 8]}, {[1, 9]}];
       Row[2] saved := rows;
       int i = 1;
       int j = 0;
       int& cell = rows[i].cells[j];
       rows[i].cells = [10, 9];
       return 2 |cell != 10|;
       rows[i] = {[20, 9]};
       return 3 |cell != 20|;
       rows = [{[7, 8]}, {[40, 9]}];
       cell += 2;
       return 4 |saved[1].cells[0] != 1 || rows[0].cells[0] != 7|;
       return rows[1].cells[0];
   }

This returns 42. The reference follows replacements of the field, the
row, and the whole array at its captured coordinates. The earlier copy
keeps its own cells. You can also take ``&rows[i].cells[j]`` or pass
``rows[i].cells[j]`` to a reference parameter. Both arrays must be
non-nullable and one-dimensional. The borrow lasts at most as long as
the owning local. An immutable local supplies a read-only borrow. For a
nullable cell, check the borrowed value again after a write that can
clear it. See the `nested cell borrow example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/fixed_row_cell_borrows.co>`_.

Rank and extents
----------------

Write the element type followed by one pair of brackets per dimension.
The number of dimensions is the array's rank. An integer literal or a
named integer constant in brackets fixes the length of that dimension.
For example, after ``const usize COLS = 3;``, ``int[COLS]`` and
``int[3]`` are the same type. The value must fit in ``usize`` on the
target and may be zero. An extent can use a visible file, namespace, or
type constant, including one declared later. Empty brackets leave the
length unspecified.
A mutable ``int[]`` can grow. ``values::size`` gives the number of
elements in the outer dimension.

A ``T... name`` parameter receives a ``T[]`` array. See
`Variadic parameters <../expressions/Calls.rst#variadic-parameters>`_
for passing an array or supplying individual elements.

Dimensions are written from the outside in. ``int[2][3]`` holds two rows
of three integers each. In ``int[][] rows = [[1, 2]]``, the first row
establishes a length of two for later rows. Assigning
``[[3, 4], [5, 6]]`` to ``rows`` changes the number of rows while
preserving their length.

Copying ``int[][]`` copies every row. After ``def saved := rows;``,
a write to ``rows[1][1]`` leaves ``saved[1][1]``
at its original value. Reading a row into a separate array local also
copies its cells. See the `runnable growable matrix example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-rectangular-array.co>`_.

Use one index per dimension. In the `rectangular array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array.co>`_, the second
row is ``[4, 5, 42]``, so ``rows[1][2]`` returns 42. Cloth checks the row
index before evaluating the column index. If the selected row is empty,
every column index is out of bounds.

Nullable arrays
---------------

A ``?`` marks the type immediately before it. In ``int?[]``, each
element can be ``null``. In ``int[]?``, the array itself can be ``null``.
For example, ``int?[2]`` can hold ``[0, null]``.

An ``int[2]?`` local can hold ``null`` or a pair of integers. Assigning
``[0, 0]`` makes the pair present. Inside ``if (pair != null)``, you can
read either cell and update it if ``pair`` is mutable. Copying the local
preserves its presence and cells. In the `nullable array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-fixed-array.co>`_, clearing
the original leaves the copy present with both zeros.

A present empty array also passes a presence check. Its length is zero,
so iteration skips the body and every index is out of bounds.

A struct can hold a nullable growable array. If ``row.cells`` holds
``[42]`` when you copy ``row``, assigning ``row.cells = null`` leaves
the copy's field present with one element, ``42``. Assigning ``[]``
to the field makes it present with length zero. See the `growable
field example <../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-growable-array-fields.co>`_.

A fixed-size array can hold nullable rows. For example, ``int[3]?[2]``
holds three rows, each either ``null`` or a pair of integers. Assigning
``rows[i] = null`` clears that row. Assigning a pair makes it present
again. A copy keeps the presence and cells of every row. In the
`nullable row example <../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-array-rows.co>`_,
the second row in the saved array still holds 42 after the original row
is cleared.

A growable ``int[]?[]`` can start with ``[null]`` and later accept a
present row of any length. Appending ``[]`` establishes an inner length
of zero. Later present rows must have that length, even after ``clear()``.
``removeAt`` returns the selected row with its presence and cells intact.
See the `growable nullable row example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-rows.co>`_.

After ``if (rows[1] != null)``, the branch can read ``rows[1][0]``
directly. A named integer constant can identify the same slot.
Writing ``rows[1] = [42];`` also lets you read ``rows[1][0]`` directly.
For a nullable integer cell, ``values[1]++`` and ``values[1] += 1``
preserve presence once the cell is known to be present.

For a local array, ``append`` and ``reserve`` preserve the check. Inserting or
removing a row at a known index greater than 1 also leaves this slot
in place. Check it again if the operation can replace or shift the row,
including when the position is unknown. The same rule applies to nullable
cells. See the `array slot example
<../../../Compiler/Tests/Frontend/Driver/array-slot-presence.co>`_.

For a runtime index, bind ``int[2]? row := rows[i]`` and test
``row != null`` before indexing it. To visit each row, write
``for (int[2]? row <- rows)``.
The loop also visits absent rows. A present row of length zero passes
the presence test and has no cells to visit.

Growable arrays
---------------

Use an open outer dimension for an array whose length can change.
In ``int[] values = [1, 2]`` the declared type allows growth.
``def values = [1, 2]`` infers a fixed two-element array.

In the `growable integer example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array.co>`_, ``values``
starts with one element, 7. After ``values.append(42)`` its
``::size`` is two and ``values[1]`` returns 42. To start empty,
write ``int[] values = []``. Calling ``values.reserve(8)`` reserves
room for at least eight elements and leaves the current length intact.

The same operations work on booleans, characters, and floats. For
example, inserting ``'\0'`` between two characters increases the length
by one, and ``removeAt`` returns that character. See the `growable scalar
array example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-scalar-arrays.co>`_.

In ``int?[] values = [null, 0]``, both cells count toward the length.
Removing the first returns ``null``. Removing the second returns a
present zero, so ``?:`` keeps the zero. Copying the array preserves
each cell's presence. Use an explicitly nullable binding such as
``for (int? value <- values)`` when iterating. See the `nullable cell
example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-cells.co>`_.

If a growable array holds structs, their array fields copy recursively.
For example, after ``Row[] saved := rows``, changing
``rows[0].pair[0]`` or clearing ``rows[0].cells`` leaves the corresponding
fields in ``saved`` intact. A row returned by ``removeAt`` keeps its field
values after the original array is cleared. See the `struct cell example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-struct-cells.co>`_.

A struct method on a mutable cell, such as ``counters[i].add(2)``,
updates the stored struct. The same applies to a guarded call on a
present nullable cell. The receiver index is evaluated once.
If an index, argument, or method invalidates a borrowed
buffer, the next access through that receiver reports
``Cloth runtime error: access to an invalidated array element``. See the
`struct receiver example <../../../Compiler/Tests/Frontend/Driver/growable-struct-receivers.co>`_.

For a direct update such as ``counters[i], counters[j] += amount();``,
Cloth saves the indices and checks them against the current buffer
when writing back. A dedicated ``operator +=`` borrows the selected
struct at that point. Invalidating its buffer during the operator
still invalidates the borrow. See the `grouped destination examples
<../../../Compiler/Tests/Frontend/Driver/grouped-destinations.co>`_.

Assigning one growable array to another copies its elements. Appending
or changing a cell in either array leaves the other copy intact. A
fixed-size array can also initialize a growable one with the same
element type. Copying in the other direction requires the current
length to equal the fixed extent. When that length is known only at
runtime, a mismatch reports
``Cloth runtime error: array length does not match fixed extent``.

.. code-block:: text

   fn<int[]> takeRow(int[][] rows) {
       rows.append([1, 2]);
       rows.insert(0, [3, 4]);
       rows.reserve(8);
       def row = rows.removeAt(1);
       rows.clear();
       return row;
   }

``append(value)`` adds one element at the end. ``insert(index, value)``
places the value before the element at that ``usize`` index. Inserting
at ``values::size`` appends, so index zero is valid for an empty array.
``removeAt(index)`` requires an existing element, returns it, and shifts
the later elements left. An index beyond the insertion or removal bounds
reports ``Cloth runtime error: array index out of bounds``.

Mutation calls evaluate their arguments from left to right and use the
array's length after argument evaluation. ``clear()`` removes every
element. You can clear an empty array and insert or append again.
``reserve(count)`` requests capacity without changing the length. All
five operations require writable growable storage.

When clearing or replacing an array calls element destructors, the old
elements become inaccessible before the first destructor runs. A destructor
can clean up or mutate a different array. Mutating the array whose elements
are being disposed reports ``Cloth runtime error: cannot mutate an array
during cleanup``. The same rule applies to rectangular arrays and their
rows.

In the `insertion and removal example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-mutations.co>`_,
inserting 42 into ``[7, 9]`` at index one gives ``[7, 42, 9]``.
``removeAt(1)`` returns 42 and leaves ``[7, 9]``. The program clears the
array and appends the saved 42 to it.

For an array of rows, inserting or appending a row must preserve the
established inner shape. Clearing the outer array preserves that shape.
An indexed row such as ``rows[0]`` can reserve capacity, but its length
cannot change independently of the other rows. See the `array mutation tests
<../../../Compiler/Tests/Frontend/Driver/growable-array-mutations.test>`_.

Borrowing growable array elements
---------------------------------

Use ``&items[i]`` to take a pointer to a cell of a stored, rank-one
growable array. Use ``T& cell = items[i];`` to bind a reference, or pass
``items[i]`` directly to a reference parameter. Cloth evaluates the
array and the index once, in that order, and checks the index bounds.

.. code-block:: text

   fn bump(int& value) { value++; }

   pub fn<int> main() {
       int[] items = [40];
       items.reserve(4);
       int& first = items[0];
       def p := &items[0];
       items.append(7);
       bump(first);
       *p += 1;
       return items[0];
   }

This returns 42. An element write updates the cell seen through both
borrows. Appending into reserved capacity keeps existing cells in place.
The same rules apply to a directly stored field such as
``rows[i].value``. An immutable array supplies a read-only reference or
``const T*``. To borrow from an array returned by a function or getter,
bind the returned value to a local first.

For a local ``int?[] values``, checking ``values[0] != null`` lets you read
``values[0]`` as an ``int`` even after a write through a reference or pointer
to ``values[1]``. A write to a copy of the array also preserves the check.
Check again after a write through a borrow of ``values[0]`` or of
``values[i]`` when ``i`` could be zero.

A reserve or append that moves the buffer invalidates every existing
borrow into it. Inserting before an existing element, removing any
element, clearing, or replacing the array also invalidates them, even
when capacity stays the same. A subsequent access reports
``Cloth runtime error: access to an invalidated array element``.
Take a fresh borrow to access a cell in the changed array. A copy of an
array has its own cells and can grow independently.

An address into a nested field also depends on each enclosing growable
array. For example, ``&pages[0].rows[0].cells[0]`` expires if
``pages``, ``pages[0].rows``, or ``pages[0].rows[0].cells``
moves, is cleared or replaced, or has an element removed. An insertion
that shifts existing elements also expires their borrows. This holds
when the innermost cells remain at the same address. A borrow taken
during a loop still names its original cell after later iterations
choose other cells.

An element address can be used in the block where it was captured and
forwarded to direct calls. The validity check follows the borrow into the
callee and runs again before a write whose right-hand side could change
the array. See the `runnable examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/array_borrows.co>`_.

Indexing and updates
--------------------

An array literal evaluates its elements from left to right. An indexed
read ``values[i]`` evaluates the array before the index. Indices are
integers starting at zero. Reading or writing with a negative index
or an index at or beyond ``values::size`` reports
``Cloth runtime error: array index out of bounds``. An empty array has
no valid index.

An indexed assignment to a mutable array local evaluates the index once and
checks its bounds before evaluating the right-hand side. If computing
an index can clear a nullable array or row needed to reach the destination,
the compiler rejects the write. Compute the index first and check that
the array or row is still present before assigning. A compound
assignment also reads the old element before evaluating the right-hand
side, then writes the result to the same slot. Numeric elements support
``+=``, ``-=``, ``*=``, ``/=``, ``%=``, and standalone ``++`` and ``--``.
Integer elements also support bitwise updates. For example,
``items[next()] ^= mask`` toggles the selected bits at the index returned
by the single call to ``next()``. See the
`runnable indexed update <../../../Compiler/Tests/Frontend/Driver/integer-bitwise.co>`_.

For a growable array, the selected index survives a change in storage
during the right-hand side. If ``values[i] += expression`` reserves more
space or replaces ``values`` while evaluating ``expression``, it adds to
the saved cell value and writes at index ``i`` in the current array.
If the replacement is too short, the write reports an out-of-bounds
error. An indexed read uses the array value captured before evaluating
its index. See the `growable array updates
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-values.co>`_.

For ``rows[r][c] = value``, Cloth evaluates and checks ``r`` first, then
``c``, and evaluates ``value`` only after both indices are in bounds. In
the `nested assignment example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array-write.co>`_,
``rows[1][2] = 7`` changes one cell. The earlier copy still holds 42 at
``saved[1][2]``, and the program returns 7.

The expression ``values[index()] += 2`` calls ``index()`` once. In the
65-bit example the call prints one line containing ``1``, and the update
changes the selected element from 40 to 42. See the `indexed update
example <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-update.co>`_.

For comparison with ``==`` and ``!=``, see `Array equality
<../expressions/Operators.rst#array-equality>`_. For the values a
``for`` loop visits, see `Array iteration
<../statements/ControlFlow.rst#array-iteration>`_.

For native array support and the byte distance between integer elements,
see `Fixed-size arrays in object files
<../../compiler/driver/Objects.rst#fixed-size-arrays>`_ and
`Integer storage layout <../../compiler/storage/Integers.rst>`_.
