.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Primitive and nullable types
============================

Use ``int?`` when an integer can be absent. Zero is a present value.
The first `guarded return <../statements/ControlFlow.rst#jump-guards>`_
exits with 1 if ``value`` is absent or nonzero. The second exits with
2 if ``value`` is still present after the assignment.

.. code-block:: text

   pub fn<int> main() {
       int? value = 0;
       return 1 |value == null || value != 0|;
       value = null;
       return 2 |value != null|;
       return 42;
   }

Both guards are false, so the program returns 42. See the
`nullable integer test <../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-integer.co>`_.

Numeric types
-------------

``int`` is a signed 32-bit integer. Write ``int<N>`` or
``unsigned int<N>`` for a width from 1 through 65,536 bits. For example,
``int<12>`` ranges from -2048 through 2047 and ``unsigned int<12>``
ranges from 0 through 4095. Use ``int<12>::min`` or ``int<12>::max``
to name a limit directly.

Use the bit width to select bits. For example, ``int<12>::size`` is two
bytes, but ``int<12>::type::width`` is 12. The highest bit you can read
or write is bit 11. The other four bits of storage are padding.

``isize`` and ``usize`` are the signed and unsigned integers whose width
matches the target pointer. A ``usize`` is 32 bits on a 32-bit target
and 64 bits on a 64-bit target. You can use constants of either type
as bit indices. You cannot slice a value of either type.
For target selection and storage size, see
`Target width <../../compiler/Flags.rst#target-width>`_
and `Integer storage layout <../../compiler/storage/Integers.rst>`_.

Floating-point widths
---------------------

Plain ``float`` means ``float<32>``. In ``float<W>``, write a width from
1 through 65,536. The smallest format uses four bits. The spellings
``float<1>``, ``float<2>``, ``float<3>`` and ``float<4>`` all name that same
type, including in overloads and generic arguments. The expression
``float<2>::type::width`` returns 4.

A decimal literal rounds directly to its destination format. Addition,
subtraction, multiplication and division round to the result format
before the next operation uses the value. Rounding chooses the nearest
representable value, breaking ties toward the even significand.

.. code-block:: text

   fn<float<14>> add14(float<14> x, float<14> y) = x + y;
   fn<float<873>> unitStep(float<873> x) = (x + 1.0) - x;

The next value after 1 in ``float<14>`` is 1.00390625. The call
``add14(1.0, 0.001953125)`` lands exactly halfway and returns 1.
At 873 bits, ``unitStep`` returns 1 even when ``x`` is two raised to
the power 846. See the `linked examples
<../../../Compiler/Tests/Frontend/Driver/arbitrary-floats.co>`_ and
`numeric conversions <../expressions/Operators.rst#numeric-conversions>`_.

For an effective width W, one bit holds the sign, E bits hold the
exponent and the remaining W − E − 1 bits hold the fraction. Normal
values have an implicit leading one and an exponent bias of
2 raised to the power E − 1, minus one. A zero exponent encodes
signed zero or a subnormal. An all-ones exponent encodes infinity
or NaN. Positive and negative zero compare equal. Every ordered
comparison with NaN is false, and ``NaN != NaN`` is true. Arithmetic
may replace a NaN payload with a canonical NaN.

.. list-table::
   :header-rows: 1

   * - Effective width
     - Exponent bits
     - Stored fraction bits
   * - 4
     - 2
     - 1
   * - 16
     - 5
     - 10
   * - 32
     - 8
     - 23
   * - 64
     - 11
     - 52
   * - 128
     - 15
     - 112

Between rows, interpolate the exponent count linearly and round up
to the next whole bit. Above 128, each doubling adds four exponent
bits, with the same interpolation between doublings. For example,
``float<873>`` has 26 exponent bits and 846 stored fraction bits.
``float<65536>`` has 51 exponent bits and 65,484 stored fraction bits.

The sign occupies the highest bit of the effective width. The exponent
comes next, followed by the fraction down to bit zero. For example,
the sign of a ``float<2>`` is bit 3. These
`bit slices <../expressions/Operators.rst#reading-integer-and-floating-point-bits>`_
read all three fields of a ``float<14>``.

.. code-block:: text

   const float<14> CUSTOM = -1.5;
   const unsigned int<1> CUSTOM_SIGN = CUSTOM[13];
   const unsigned int<5> CUSTOM_EXPONENT = CUSTOM[12..8];
   const unsigned int<8> CUSTOM_FRACTION = CUSTOM[7..0];

The sign is 1, the biased exponent is 15 and the stored fraction is
``0x80``. The full slice ``CUSTOM[13..0]`` gives ``0x2F80``. See the
`floating-point encoding examples
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-floats.co>`_.

Booleans and text
-----------------

A ``bool`` holds ``true`` or ``false``. A ``char`` holds one Unicode
scalar value, including ``'\0'``. Use single quotes for a character and
double quotes for a ``string``, as in ``'A'`` and ``"Cloth"``.

Other built-in types
--------------------

``void`` names an empty result list, as in ``fn<void> reset() {}``.
``Object`` is the root class type. A class instance can be passed to an
``Object`` parameter. For operations on the resulting reference, see
`Object ownership <../objects/Ownership.rst>`_.

``typeinfo`` holds a description such as ``int<12>::type``.
For querying a width, array rank, or extent, see `Type information
<../expressions/Access.rst#type-information>`_. The standard library struct
``Range<T>`` holds two numeric endpoints and an end-inclusion flag. The
prelude makes the type available in every source file. See
`Ranges and membership <../expressions/Operators.rst#ranges-and-membership>`_.

Nullable values
---------------

Append ``?`` to the type that can be absent. A nullable value is either
``null`` or a value of its underlying type. Testing ``value == null``
checks for absence. A present ``false``, ``0.0``, or ``'\0'`` keeps its
value. The same rule applies to the first enum case and to a struct
whose fields are all zero.

An empty range is also a present value. With ``Range<int>? bounds = 13..13``,
``bounds != null`` is true even though a loop over those bounds visits no
integers. Assigning ``null`` makes the range absent. See the
`nullable range example <../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-integer-range.co>`_.

Use ``value ?: fallback`` to supply a value when the left operand is
absent. To handle several cases separately, use a
`match <../statements/ControlFlow.rst#match-expressions-and-statements>`_.
For example, the `directory query <../../../Compiler/Stdlib/README.rst#paths-files-and-text>`_
distinguishes ``true``, ``false`` and ``null``.

For evaluation order, see `Evaluation and updates
<../expressions/Operators.rst#evaluation-and-updates>`_. For the position
of ``?`` in an array type, see `Rank and extents <Arrays.rst#rank-and-extents>`_.
To call a method only when its receiver is present, see `Member access
<../expressions/Access.rst>`_.
