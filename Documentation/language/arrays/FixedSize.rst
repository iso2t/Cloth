.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Fixed-size arrays
=================

In ``int[3]``, the number in brackets fixes the length of the array. This
length is the *extent* of the dimension. Each additional pair of brackets
adds a dimension. The number of dimensions is the *rank*.

Use an integer literal or a visible integer constant for the extent. After
``const usize COLS = 3;``, ``int[COLS]`` and ``int[3]`` are the same type.
The constant can belong to a file, namespace or type and can be declared
later. Its value must fit in ``usize`` on the target. Zero is valid.

.. code-block:: text

   fn<int> last() {
       int[3] counts = [4, 8, 12];
       return counts[2];
   }

The last index of ``counts`` is 2, so ``last()`` returns 12. The extent is
part of the declared type. A list of elements must supply exactly three
values. See `Copying <Copying.rst>`_ for how assignment affects them.

Use ``values::size`` to read the length of the outer dimension. Empty brackets
leave that length unspecified. A mutable `growable array <Growable.rst>`__
such as ``int[]`` can change length. A `variadic parameter
<../functions/Variadics.rst>`__ written ``T... name`` receives a ``T[]``
array.

Repeating a value
-----------------

Write ``[value; count]`` to repeat one value. The count follows the same
rules as a fixed extent. If the destination gives the length, you can
write ``_`` for the count.

.. code-block:: text

   const usize WIDTH = 3;

   fn<int> example() {
       def flags := [false; 32];
       int[2][WIDTH] grid = [[7; _]; _];
       grid[0][1] = 42;
       return grid[1][1];
   }

The type of ``flags`` is ``bool[32]``. The inner ``_`` takes the width
of three from the row type and the outer ``_`` takes the height of two.
The rows have independent cells, so the function returns 7.

An explicit count must match a fixed destination. A growable array
can receive ``[7; 3]``, but neither ``int[]`` nor an untyped ``def``
supplies a length for ``[7; _]``. The count placeholder is independent
of any `pipeline input <../expressions/Pipelines.rst>`__.

Filling the remaining cells
---------------------------

End the list with ``...value`` to fill the remaining cells of a fixed
array. In ``int[5] ids = [7, 9, ...-1];`` the last three cells hold
``-1``. The prefix must fit. Only one fill is allowed, and it needs a
value even when the prefix already fills the array. Use ``...default``
for the `element type's default <../expressions/Defaults.rst>`__.

Cloth evaluates the prefix from left to right, then evaluates the
shared expression once. Both forms evaluate that expression even if
there are zero cells to fill.

.. code-block:: text

   fn<int> next(int& count) {
       count++;
       return count;
   }

   fn<int> calls() {
       int count = 0;
       int[4] values = [next(count), ...next(count)];
       int[0] empty = [next(count); _];
       return count;
   }

The two calls in the first literal produce ``[1, 2, 2, 2]``. The last
call increments ``count`` once more, so ``calls()`` returns 3.

You can repeat copyable scalar values and fixed arrays of them. Cloth
rejects a repeated class handle, struct or growable row. For nullable
cells, ``null`` and ``default`` can fill the array with absent values
without copying an owner.

`Arrays <index.rst>`__
