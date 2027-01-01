.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Default values
==============

Write ``default`` when the surrounding code gives the type and you
want its initial value. For example, a fixed byte buffer starts with
every cell set to zero.

.. code-block:: text

   const usize LINE_CAPACITY = 128;

   fn<int> clear() {
       unsigned int<8>[LINE_CAPACITY] line = default;
       unsigned int<8>& first = line[0];
       first = 42;
       line = default;
       return first -> int;
   }

Assigning ``default`` to ``line`` resets its cells in place. The
`reference <../arrays/Borrowing.rst>`__ still names the first cell,
so ``clear()`` returns zero.

Choosing the type
-----------------

A declared type, assignment destination, function result or parameter
can supply the type. A local still needs an initializer. Writing
``def item = default;`` gives the compiler no type to use and reports
``C3164``. A shared ``default`` needs a single destination type.

.. code-block:: text

   fn<int[3]> emptyRow() = default;
   fn<int> first(int[3] row) = row[0];

   fn<int> read() {
       int[3] row = emptyRow();
       return first(default) + first(row);
   }

Both calls to ``first`` receive three zeros. To choose another
value for every cell, use a
`repetition literal <../arrays/FixedSize.rst#repeating-a-value>`__.

Values by type
--------------

* Integers and floating-point values start at zero. A ``bool`` starts
  at ``false``, a ``char`` at ``'\0'`` and a ``string`` at ``""``.
* A nullable type starts at ``null``, regardless of the payload type.
* A fixed array gives each cell its element type's default. A growable
  array starts empty. This applies at each dimension, so ``int[2][]``
  starts with two empty rows. Those rows establish a width of zero
  under the `rectangular array rules <../arrays/Multidimensional.rst>`__.
  An ``int[][]`` starts with no rows, so the first row you
  append sets the width.
* A struct gives each stored field its default. The completed value
  must satisfy its `type invariants <../guards/Invariants.rst>`__,
  including when the struct is a field or an array element.
* A `variant <../declarations/Variants.rst#choosing-a-default>`__ uses
  its explicitly marked ``default`` case. Each field in that case must
  have a default. Case order has no effect on this choice.

Required class handles, enums and variants without a marked case
produce ``C3164``. This also applies to a struct with a required field
that has no default.

The position of ``?`` matters for `nullable arrays <../arrays/Nullable.rst>`__.
In ``int?[4] cells = default;`` the array exists and each cell is
absent. In ``int[4]? row = default;`` the array itself is absent.
Writing ``int?[4] cells = [0; _];`` makes all four zeros present.

`Expressions <index.rst>`__
