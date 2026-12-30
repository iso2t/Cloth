.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Floating-point types
====================

``float`` means ``float<32>``. To choose another precision, write ``float<W>``
with a width from 1 through 65,536 bits.

The smallest format uses four bits. The spellings ``float<1>`` through
``float<4>`` all name the same type, even in overloads and generic arguments.
For example, ``float<2>::type::width`` returns 4.

A decimal literal rounds directly to its destination format. Addition,
subtraction, multiplication and division round to the result format
before the next operation uses the value. Rounding chooses the nearest
representable value, breaking ties toward the even significand.

.. code-block:: text

   fn<float<14>> add14(float<14> x, float<14> y) = x + y;
   fn<float<873>> unitStep(float<873> x) = (x + 1.0) - x;

In ``float<14>`` the next representable number above 1 is 1.00390625. The
exact sum in ``add14(1.0, 0.001953125)`` is halfway between them, so the tie
rule gives 1. In the 873-bit format, ``unitStep`` returns 1 even when ``x`` is
2 raised to the power 846. See `numeric conversions
<../expressions/Conversions.rst>`_.

Sign, exponent and fraction
---------------------------

For an effective width ``W``, one bit holds the sign, ``E`` bits hold the
exponent and the remaining ``W − E − 1`` bits hold the fraction. Normal values
have an implicit leading one. The exponent bias is ``2^(E − 1) − 1``.

A zero exponent encodes signed zero or a subnormal. An all-ones exponent
encodes infinity or NaN. Positive and negative zero compare equal. Every
ordered comparison with NaN is false, and ``NaN != NaN`` is true. Arithmetic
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
`bit slices <../operators/BitSlices.rst#reading-integer-and-floating-point-bits>`_
read all three fields of a ``float<14>``.

.. code-block:: text

   const float<14> CUSTOM = -1.5;
   const unsigned int<1> CUSTOM_SIGN = CUSTOM[13];
   const unsigned int<5> CUSTOM_EXPONENT = CUSTOM[12..8];
   const unsigned int<8> CUSTOM_FRACTION = CUSTOM[7..0];

The sign is 1, the biased exponent is 15 and the stored fraction is
``0x80``. The full slice ``CUSTOM[13..0]`` gives ``0x2F80``.

`Types <index.rst>`__
