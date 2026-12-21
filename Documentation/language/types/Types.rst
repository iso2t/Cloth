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

``isize`` and ``usize`` are the signed and unsigned integers whose width
matches the target pointer. A ``usize`` is 32 bits on a 32-bit target
and 64 bits on a 64-bit target. For target selection and the space an
integer occupies, see `Target width <../../compiler/Flags.rst#target-width>`_
and `Integer storage layout <../../compiler/storage/Integers.rst>`_.

``float`` is a 32-bit floating-point type. The explicit widths are
``float<16>``, ``float<32>``, and ``float<64>``. Each arithmetic result
is rounded to the operand type before the next operation uses it. For
example, when ``x`` is a ``float<32>`` holding 16777216, ``(x + 1.0) - x``
is zero because the sum rounds back to ``x``. A cast names its destination
type. See
`Numeric conversions <../expressions/Operators.rst#numeric-conversions>`_.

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
