.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Numeric types and methods
=========================

The standard library prelude makes ``Number`` available in every source file.
Use it in a bound such as ``fn<T> twice<T: Number>(T value) = value + value;``.
Signed and unsigned integers, target-sized integers, and floating-point
types satisfy this interface. A numeric type parameter retains its caller's
exact type. Classes can implement ``Number`` explicitly and provide the
operators their callers use.

The ``Integer`` and ``Float`` declarations supply methods directly on
numeric values. The result type ``self`` has the receiver's exact width
and signedness.

.. code-block:: text

   fn<string> hexByte(unsigned int<8> value) = value.toStringRadix(16);

``hexByte(42)`` returns ``"2a"``.

Magnitude, bounds and sign
--------------------------

``x.abs()`` returns the magnitude of ``x``. On a float it clears the
sign bit, so negative zero becomes positive zero. The smallest signed
integer has no positive counterpart at its width. Calling ``abs()`` on
that integer causes a runtime error.

``x.clamp(low, high)`` returns ``low`` when ``x < low``, ``high`` when
``x > high`` and ``x`` otherwise. The arguments and result have the
receiver's type. Reversed bounds and NaN bounds cause a runtime error.

``x.signum()`` returns an ``int`` equal to −1, 0 or 1 according to the
sign of the receiver. Either signed zero returns 0. NaN is an error.

Integers
--------

Use ``a.smaller(b)`` to select the lesser of two integers of the same type. On
an ``unsigned int<65>`` the comparison is unsigned and the result keeps all 65
bits. These methods also work on ``isize`` and ``usize``.

The methods ``leadingZeros()`` and ``trailingZeros()`` count zero bits at the
integer's declared width. Each returns a ``usize``. For zero, both counts
equal the width.

Use ``toStringRadix(base)`` to write an integer as a string. The base is an
``int`` from 2 through 36. A base outside this range causes a runtime error.
The default formatter ``value::str`` uses base ten.

Formatting floating-point values
--------------------------------

The default float formatter writes the fewest significant decimal digits
that round back to the stored value at its original width. For example,
``println(1.543)`` prints ``1.543``, while a ``float<64>`` holding
``1.0000000000000002`` keeps its final digit. Negative zero prints as ``-0``.
All widths use scientific notation for decimal exponents below -4. At the
upper end, scientific notation starts at exponent 5 for ``float<16>``, 9
for ``float<32>``, and 17 for ``float<64>``. At other widths the threshold
is two plus the integer part of ``p × log10(2)``, where ``p`` includes
the implicit leading bit.

Constrained numbers
-------------------

Use ``value::accepts(candidate)`` to ask whether a number fits the declared
bounds. The ``Constrained`` state of ``Number`` carries a ``NumberBounds``
value with three fields, ``Number lower``, ``Number upper`` and
``bool upperInclusive``. Its ``accepts(Number candidate)`` method returns a
``bool``. The lower bound is always included. The upper bound counts only when
``upperInclusive`` is true. See `querying a constraint
<../../language/guards/Constraints.rst#querying-the-constrained-state>`__.

`Standard library <../index.rst>`__
