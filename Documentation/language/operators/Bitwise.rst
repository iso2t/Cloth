.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Bitwise operations and shifts
=============================

Unary ``~`` flips every bit at the integer's declared width.
For example, complementing an ``unsigned int<8>`` whose value is 1
gives 254.

AND (``&``) keeps bits set in both operands. OR (``|``) keeps bits set in
either operand. XOR (``^``) keeps bits set in exactly one. For example,
``46 & 43`` gives 42, ``46 | 43`` gives 47 and ``46 ^ 43`` gives 5.

Both operands must have the same integer type. A literal can take its type
from the other operand. The result keeps that type, including its width and
signedness. Cloth evaluates both operands once, from left to right, even
when the first is zero.

Write ``(flags & mask) == mask`` to test whether all the selected bits
are set. A cast binds more tightly than ``&``, so ``n -> int & mask``
means ``(n -> int) & mask``.

Shifts
------

A left shift (``<<``) fills the low bits with zeros and discards bits past the
declared width. A right shift (``>>``) copies the sign bit for signed integers
and fills the high bits with zeros for unsigned integers.

For example, an ``int<8>`` holding -3 and an ``unsigned int<8>`` holding 253
start with the same bits. Shifting each right by one gives -2 for the signed
value and 126 for the unsigned value.

The result has the left operand's integer type. A literal on the left
can take its type from the result context. The count can have any
integer type, including ``usize``. For a 12-bit value the valid counts
are 0 through 11. A count of zero returns the original value. Cloth
diagnoses an invalid count at compile time when it knows the count and
width, and checks a computed count at runtime before narrowing it.

.. code-block:: text

   fn<unsigned int<12>> toggle(unsigned int<12> flags, usize bit) {
       unsigned int<12> mask = 1 << bit;
       return flags ^ mask;
   }

``toggle(0x800, 3)`` returns ``0x808``. On a mutable integer, use
``flags |= mask`` to set the selected bits, ``flags &= ~mask`` to clear
them, or ``flags ^= mask`` to toggle them. Use ``<<=`` and ``>>=`` to
shift in place.

`Operators <index.rst>`__
