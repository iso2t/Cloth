.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type information
================

``Type::type`` and ``value::type`` produce a ``typeinfo`` value. On a binding,
the query describes the declared type, including nullable markers and fixed
extents. Use a second ``::`` to inspect it.

.. code-block:: text

   fn<usize> rows() = int[2][3]::type::extent;
   fn<usize> columns() = int[2][3]::type::element::extent;
   fn<bool> unsignedByte() = unsigned int<8>::type::isunsigned;

``::isarray`` and ``::hasextent`` test for an array and a known outer extent.
``::rank`` counts the dimensions. ``::element`` removes the outer dimension
and returns another ``typeinfo``. ``::extent`` requires an array with a
statically known outer extent. The two queries above give 2 and 3.

``::isnumeric`` and ``::isunsigned`` are boolean queries. ``::width`` gives
the bit width of an integer or float as a ``usize``. For example,
``int<12>::type::width`` gives 12. Asking for the width of a string
or the element type of a scalar is a compile-time error.

A constant initializer can compare descriptors of known types and use
their boolean and numeric queries. It can also use the storage size of
a nullable scalar, such as ``int?::size``. The width of ``usize`` and
``isize`` follows the compilation target. Here the column count sizes a
row parameter.

.. code-block:: text

   const usize COLUMNS = int[2][3]::type::element::extent;
   fn<int> last(int[COLUMNS] row) = row[COLUMNS - 1];

You can use the same count directly in a numeric constraint or a constant
array index. A null check on ``row[int[0]::type::extent]`` also covers
``row[0]`` until a write can change the cell. Likewise, ``row['x'::size]``
and ``row[4]`` refer to the same cell.

`Expressions <index.rst>`__
