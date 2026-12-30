.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Integer arithmetic
==================

For integers, ``+``, ``-``, ``*`` and ``**`` compute addition,
subtraction, multiplication and exponentiation at the operand width.
The result wraps when the mathematical value exceeds that width.
For example, adding 1 to the largest ``int<12>``, 2047, gives -2048.

Signed division truncates toward zero. A nonzero remainder has the
sign of the dividend, so ``-7 / 3`` gives -2 and ``-7 % 3`` gives -1.
The operators ``/``, ``%``, ``/=``, and ``%=`` evaluate both operands
once in source order.

The compiler diagnoses division and power errors in literal operands
and checks known shift counts. In a `constant initializer
<../bindings/Constants.rst>`_, these diagnostics
apply only to operations the compiler evaluates. An arithmetic or conversion
error at runtime flushes standard output, writes one diagnostic to standard
error, and ends the program with status 1.

.. list-table::
   :header-rows: 1

   * - Operation
     - Compile-time diagnostic
     - Runtime message
   * - Integer division or remainder by zero
     - ``C3050``
     - ``Cloth runtime error: integer division by zero``
   * - Signed minimum divided by -1, including remainder
     - ``C3051``
     - ``Cloth runtime error: signed integer division overflow``
   * - Integer power with a negative exponent
     - ``C3018``
     - ``Cloth runtime error: negative integer exponent``
   * - Negative shift count or count at least as large as the left operand's bit width
     - ``C3149``
     - ``Cloth runtime error: shift count out of range``

See `Floating-point types <../types/FloatingPoint.rst>`_ for rounding
in floating-point arithmetic and `Shifts <Bitwise.rst>`_ for count limits.

`Operators <index.rst>`__
