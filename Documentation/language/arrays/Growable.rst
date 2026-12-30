.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Growable arrays
===============

Write ``int[] values = [1, 2];`` if you plan to add or remove elements.
Writing ``def values = [1, 2];`` infers a fixed two-element array.

Changing the length
-------------------

Start with ``int[] values = [];`` for an empty array. Calling
``values.reserve(8)`` makes room for at least eight elements while keeping
``values::size`` at zero. Calling ``values.append(42)`` then sets the length
to one and puts 42 at index zero.

The following function works on whole rows. If ``rows`` starts empty, the two
insertions produce ``[[3, 4], [1, 2]]``. Removing the second row saves
``[1, 2]``, which the function returns even after clearing ``rows``.

.. code-block:: text

   fn<int[]> takeRow(int[][] rows) {
       rows.append([1, 2]);
       rows.insert(0, [3, 4]);
       rows.reserve(8);
       def row = rows.removeAt(1);
       rows.clear();
       return row;
   }

* ``append(value)`` adds an element at the end.
* ``insert(index, value)`` puts the value before the element at that
  ``usize`` index. Inserting at ``values::size`` appends, so zero is valid
  for an empty array.
* ``removeAt(index)`` returns the element at an existing index and shifts
  the following elements left.
* ``clear()`` removes every element. You can clear an empty array and insert
  or append again.
* ``reserve(count)`` requests capacity without changing the length.

All five methods need a writable growable array. Cloth evaluates the arguments
from left to right, then uses the array's current length. An invalid insertion
or removal index reports ``Cloth runtime error: array index out of bounds``.

In the `insertion and removal example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-mutations.co>`_,
inserting 42 into ``[7, 9]`` at index one gives ``[7, 42, 9]``.
``removeAt(1)`` returns 42 and leaves ``[7, 9]``. The program clears the
array and appends the saved 42 to it.

For an array of rows, inserting or appending a row must preserve the
established inner shape. Clearing the outer array preserves that shape.
An indexed row such as ``rows[0]`` can reserve capacity, but its length
cannot change independently of the other rows.

Element types
-------------

Booleans, characters and floats support the same operations. For example, a
``'\0'`` character occupies one element and ``removeAt`` returns it like any
other character.

In ``int?[] values = [null, 0]``, both cells count toward the length.
Removing the first returns ``null``. Removing the second returns a
present zero, so ``?:`` keeps the zero. Copying the array preserves
each cell's presence. Use an explicitly nullable binding such as
``for (int? value <- values)`` when iterating.

Copying and updating elements
-----------------------------

Assigning one growable array to another copies its elements. Appending or
changing a cell in either array leaves the other copy intact.

A fixed-size array can initialize a growable one with the same element type.
Copying in the other direction requires the current length to equal the
fixed extent. If the length is known only at runtime, a mismatch reports
``Cloth runtime error: array length does not match fixed extent``.

If a growable array holds structs, their array fields copy recursively.
For example, after ``Row[] saved := rows``, changing
``rows[0].pair[0]`` or clearing ``rows[0].cells`` leaves the corresponding
fields in ``saved`` intact. A row returned by ``removeAt`` keeps its field
values after the original array is cleared.

A struct method on a mutable cell, such as ``counters[i].add(2)``,
updates the stored struct. The same applies to a guarded call on a
present nullable cell. The receiver index is evaluated once.
If an index, argument, or method invalidates a borrowed
buffer, the next access through that receiver reports
``Cloth runtime error: access to an invalidated array element``.

For a direct update such as ``counters[i], counters[j] += amount();``,
Cloth saves the indices and checks them against the current buffer
when writing back. A dedicated ``operator +=`` borrows the selected
struct at that point. Invalidating its buffer during the operator
still invalidates the borrow.

When clearing or replacing an array calls element destructors, the old
elements become inaccessible before the first destructor runs. A destructor
can clean up or mutate a different array. Mutating the array whose elements
are being disposed reports ``Cloth runtime error: cannot mutate an array
during cleanup``. The same rule applies to rectangular arrays and their
rows.

`Arrays <index.rst>`__
