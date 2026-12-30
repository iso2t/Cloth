.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Borrowing array elements
========================

A reference such as ``int& first = items[0];`` gives a cell a second name.
Assigning to ``first`` changes ``items[0]``. With a fixed-size array, the cell
stays in place for the life of the local. With a growable array, some
operations can invalidate the reference.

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

Replacing ``items`` changes the value of ``first`` from 1 to 40. Adding two
through ``first`` leaves ``items[0]`` at 42. The copy still begins with 1.

You can also write ``int* p = &items[i];`` or pass ``items[i]`` directly to an
``int&`` parameter. For an immutable array, use a read-only reference such as
``int& view := items[i];``, a ``final int&`` parameter or a ``const int*``
pointer. Each borrow lasts at most as long as the local array. A function that
receives an array by value has its own cells.

The array local must be non-nullable and eagerly bound. Its cells can
hold numbers, booleans, characters, class handles, and nullable forms
of these types.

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

The assignment to ``rows[0]`` replaces the row. The reference ``value`` still
names its field, so ``value += 2`` updates the new row to ``{42}``.

You can also take ``&rows[i].value`` or pass ``rows[i].value`` to a
reference parameter. The same rules apply to nested fields such as
``rows[i].left.value``. If a replacement can clear a nullable field, check
it again before reading its payload.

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

Setting ``row`` and ``col`` to zero has no effect on ``cell``. It still names
``grid[1][2]``. Replacing the row changes that cell to 20, replacing the grid
changes it to 40 and the final addition brings it to 42. The saved copy still
has 1 at those coordinates.

The same rules apply to ``int* p = &grid[row][col];``, to a reference argument
such as ``bump(grid[row][col]);`` and to higher dimensions such as
``cube[plane][row][col]``. Check a nullable cell again after a write that
could clear it.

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

The reference ``cell`` still points to ``rows[1].cells[0]``. Replacing the
``cells`` field changes the value there to 10. Replacing the row changes it to
20 and replacing the whole array changes it to 40. After ``cell += 2``,
``rows[1].cells[0]`` holds 42 and ``saved[1].cells[0]`` still holds 1.

Both arrays must be non-nullable and one-dimensional. You can take
``&rows[i].cells[j]`` or pass ``rows[i].cells[j]`` to a reference parameter.
As with a multidimensional cell, check a nullable value again after a write
that can clear it.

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

The call to ``reserve`` leaves room to append 7 without moving the buffer.
Both ``first`` and ``p`` still refer to the first element. Each adds one to
it, so ``main`` returns 42.

You can also borrow a stored field such as ``rows[i].value``. An immutable
array supplies a read-only reference or ``const T*``. To borrow from an array
returned by a function or getter, bind the returned value to a local first.

For a local ``int?[] values``, checking ``values[0] != null`` lets you read
``values[0]`` as an ``int`` even after a write through a reference or pointer
to ``values[1]``. A write to a copy of the array also preserves the check.
Check again after a write through a borrow of ``values[0]`` or of
``values[i]`` when ``i`` could be zero.

When a borrow expires
~~~~~~~~~~~~~~~~~~~~~

A call to ``reserve`` or ``append`` invalidates every borrow into the array if
it moves the buffer. Inserting before an existing element, removing any
element, clearing the array or replacing it invalidates those borrows even
when capacity stays the same.

Using an expired borrow reports ``Cloth runtime error: access to an
invalidated array element``. Take a fresh borrow after the change. A copy has
its own cells and can grow independently.

A nested borrow depends on every enclosing growable array. For
``&pages[0].rows[0].cells[0]``, the same rules apply to ``pages``,
``pages[0].rows`` and ``pages[0].rows[0].cells``. Removing a page invalidates
the borrow even if the innermost cell hasn't moved.

A borrow taken during a loop still names its original cell after later
iterations choose other cells.

An element address can be used in the block where it was captured and
forwarded to direct calls. The validity check follows the borrow into the
callee and runs again before a write whose right-hand side could change
the array.

`Arrays <index.rst>`__
