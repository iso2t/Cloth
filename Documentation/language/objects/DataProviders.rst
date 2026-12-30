.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Data providers
==============

Write the name of a data provider after ``::`` to query a type or a value. For
example, ``int<8>::max`` gives the largest signed 8-bit integer and
``text::size`` gives the length of a string.

What size counts
----------------

Use ``::size`` on a scalar type for its size in bytes, on an array for its
outer length and on a string for its number of Unicode scalar values.

* ``int<12>::size`` gives the storage size in bytes. Integers, floats,
  booleans, and characters have a storage size. On a nullable scalar,
  the size includes its presence representation. The query also accepts
  nullable types such as ``Mode?`` for an enum, ``Object?``, and ``typeinfo?``.
  See `Nullable storage
  <../../compiler/storage/Aggregates.rst>`_.
* ``int[2][3]::size`` gives 2, the outer extent. On an array value,
  ``values::size`` gives the current outer length. An array type with an
  open outer dimension has no fixed count to query.
* On a string value, ``text::size`` returns the number of Unicode scalar
  values as a ``usize``. An empty string has size 0 and ``"Cloth"`` has
  size 5. In ``"é\0😀"``, the accented letter, embedded NUL, and emoji
  each count once. A combining mark also counts separately from its base
  letter.

Limits, text and enum cases
---------------------------

* ``int<8>::min`` and ``int<8>::max`` give -128 and 127. Integers and floats
  supply both limits. Querying a nullable numeric value this way requires
  its payload to be present.
* ``value::str`` formats a value as a ``string``. A type can provide its own
  representation with ``operator ::str() -> string``. The same formatter
  supplies text for `string interpolation <../expressions/Interpolation.rst>`_.
* For an enum ``Mode``, ``Mode::values`` gives an array of its cases in
  declaration order. On a case value, ``mode::name`` gives its name. You can
  use the case count, name, or tag in a `constant initializer
  <../declarations/Enums.rst>`_. A null check on ``row[Mode.On -> int]``
  also covers ``row[1]`` when ``On`` has tag 1 and the cast is built in.

Queries in constant expressions
-------------------------------

A constant initializer can use another constant's size or numeric limits.
Given ``const int<8> SAMPLE = 42;``, ``SAMPLE::max`` gives 127 and
``SAMPLE::size`` gives 1. If the expression on the left is a call, as in
``read()::max``, the call still runs.

The compiler can count scalars in string literals, named string constants,
and concatenations of constant strings. You can use the result as a named
array extent, a constraint bound, or a constant array index. In this
`runnable example <../../../Compiler/Tests/Frontend/Driver/Inputs/string-size.co>`_,
the embedded NUL counts toward the four elements of ``items``.

.. code-block:: text

   const string PREFIX = "é\0界";
   const usize WIDTH = (PREFIX + "😀")::size;
   fn<int> last(int[WIDTH] items) = items[WIDTH - 1];

`Objects <index.rst>`__
