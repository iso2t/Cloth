.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Bit slices
==========

A bit slice selects a contiguous part of the representation of a
number. A read extracts those bits. A write changes only the selected
bits of a writable value.

Reading integer and floating-point bits
---------------------------------------

Use ``x[hi..lo]`` to read both endpoint bits and every bit between
them. Bit zero is the least significant bit, regardless of byte order.
Bit ``lo`` becomes bit zero of the result. For example,
``flags(0x1A2B3C4D)`` returns ``0xA2``.

.. code-block:: text

   fn<unsigned int<8>> flags(unsigned int<32> header) = header[27..20];

For an ``int<N>``, ``unsigned int<N>`` or ``float<N>``, the result has type
``unsigned int<K>``, where ``K = hi - lo + 1``. Plain ``int``, ``unsigned int``
and ``float`` have 32 bits. Reading ``x[i]`` is equivalent to ``x[i..i]``
and produces an ``unsigned int<1>`` with value 0 or 1. To use a bit as
a ``bool`` condition, compare it with 1.

Signed integers expose their two's-complement bits. Given
``int<5> x := -2;``, the full slice ``x[4..0]`` gives 30 and ``x[4..1]``
gives 15.

A floating-point slice reads the stored encoding, including the sign
of zero and the payload of a NaN. For example, ``SINGLE_BITS`` below
is ``0xC048F5C3`` and the biased exponent is 128. The numeric conversion
``SINGLE -> int`` gives -3.

.. code-block:: text

   const float SINGLE = -3.14;
   const unsigned int SINGLE_BITS = SINGLE[31..0];
   const unsigned int<8> EXPONENT = SINGLE[30..23];

The compiler evaluates slices of constants at compile time. For a
floating-point value, use the `effective width <../types/FloatingPoint.rst>`_
as ``N``. For example, ``float<2>`` has four bits and its sign is bit 3.
Padding in storage is outside the slice.

On 32-bit x86, a direct slice preserves the stored bits of a signaling
NaN. Passing or returning a floating-point value through an x87 register
can quiet the NaN. To preserve the exact encoding across a call, pass
or return the full-width unsigned slice, such as ``value[31..0]`` for
a ``float<32>``.

The indices must be compile-time integer expressions satisfying
``0 <= lo <= hi < N``. Named constants work in either position, including
constants of type ``isize`` or ``usize``. The number being sliced must have
a fixed width. A nullable number must be known to be present. In a generic
function, the indices must be known when the declaration is checked.
The compiler checks the bounds again at each concrete width.

Cloth evaluates ``x`` once. Its type determines how to interpret the
brackets. In ``words[i][7..4]``, the array index ``i`` can vary at runtime.
Only the bit positions must be constant. Writing ``..=`` or passing a
stored range to a number is an error. An overloaded indexer that takes
a ``Range<int>`` still accepts ``view[2..=7]``.

Writing integer and floating-point bits
---------------------------------------

Use ``=`` to replace bits in a mutable number. The replacement must
have type ``unsigned int<K>`` for a selection of ``K`` bits. An integer
literal must fit that width. For example, ``header[19] = 2;`` is an
error because one bit can hold only 0 or 1.

.. code-block:: text

   fn<unsigned int> withFlags(unsigned int header, unsigned int<8> field) {
       header[27..20] = field;
       return header;
   }

   fn<float> clearSign(float value) {
       value[31] = 0;
       return value;
   }

``withFlags(0x1A2B3C4D, 0xFF)`` returns ``0x1FFB3C4D``.
``clearSign(-3.14)`` returns ``3.14`` by clearing the sign bit.
A full-width write replaces the entire encoding. For a 32-bit float,
``value[31..0] = 0x3F800000;`` sets ``value`` to ``1.0``. A
`numeric conversion <../expressions/Conversions.rst>`_ keeps its usual meaning.
Given ``unsigned int raw := 0x3F800000;``, the expression ``raw -> float``
gives ``1065353216.0``.

A single assignment selects the containing number once, before the
right side runs. The write preserves the other bits as they are
when the right side finishes. For example, if ``change(word)`` changes
``word`` from ``0xA0`` to ``0xB0`` and returns 5, then
``word[3..0] = change(word);`` leaves ``word`` equal to ``0xB5``.
An `assignment guard <../guards/Assignments.rst>`_
such as ``word[0] = 1 |ready|;`` skips both sides when false.
A `binding constraint <../guards/Constraints.rst>`_
applies to the entire updated number.

The number can be a local, field, array cell or other writable storage.
A slice itself has no address. You cannot borrow it, write through
a second slice such as ``word[7..4][0]``, or modify a temporary copy.
Slices support plain ``=``, including
`multiple assignment <../bindings/MultipleAssignment.rst>`_.
Compound assignments, conditional assignments and postfix updates
on slices are errors.

`Operators <index.rst>`__
