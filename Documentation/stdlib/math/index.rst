.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Math functions
==============

Import ``std::math`` to use the math functions and constants. To group
temperatures into bands ten degrees wide, use ``floorDiv``. It rounds down
even for negative temperatures.

.. code-block:: text

   using std::math;

   fn<int> band(int degrees) = std::floorDiv(degrees, 10);

The temperatures −10 through −1 all fall in band −1. For example, ``band(-1)``
returns −1. Temperatures from 10 through 19 fall in band 1, so ``band(19)``
returns 1.

Division and comparison
-----------------------

These functions take two signed integers of the same type ``T`` and
return ``T``.

* ``floorDiv(x, y)`` rounds the quotient toward negative infinity.
* ``floorMod(x, y)`` returns the corresponding remainder. A nonzero
  remainder has the sign of ``y``. Both operations require a nonzero divisor.
* ``floor(first, second)`` returns the **larger** of the two integers.
  For example, ``std::floor(3, 7)`` returns 7.

Powers and magnitude
--------------------

``pow<T: Number>(T base, int exponent)`` converts both operands to
``float<64>`` for exponentiation and converts the result back to ``T``.
Large integers can lose precision.

``abs<T: Number>(T base)`` returns ``-base`` when ``base`` is negative
and otherwise returns ``base``. For the minimum signed integer, negation
wraps at the original width. The `numeric method <../numeric/index.rst>`__
checks that case.

The function ``std::factorial(n)`` multiplies the integers from 2 through
``n``. It returns 1 for both 0 and 1. For a negative input, it passes
``"Factorial is undefined for negative numbers."`` to ``std::exit``
with status -1.

The input and result share a signed integer type wide enough to represent 1,
so the minimum width is two bits. Multiplication wraps at that width. For
example, ``std::factorial(12)`` gives 479001600. Use
``std::factorial<int<64>>(20)`` to fit 20! in the result.

The function ``std::sqrt(x)`` takes and returns a ``float<64>``. For example,
``std::sqrt(9.0)`` returns ``3.0``. It preserves signed zero, positive infinity
and NaN. Negative inputs, including negative infinity, yield NaN.

Angles and trigonometry
-----------------------

``std::math`` exports the ``float<64>`` constants ``E``, ``PI``, and ``TAU``.
Its angle conversions, ``toRadians(degrees)`` and ``toDegrees(radians)``,
each take and return ``float<64>``. For example, ``toRadians(180.0)`` gives
π radians, and ``toDegrees(PI / 2.0)`` gives 90 degrees.

``sin(radians)``, ``cos(radians)``, and ``tan(radians)`` take angles in radians.
For example, ``std::sin(std::toRadians(30.0))``
is approximately ``0.5``. An infinite angle yields NaN.

``asin(x)`` and ``acos(x)`` accept values from −1 to 1 inclusive and yield
NaN outside that interval. Their results are in [−π/2, π/2] and [0, π],
respectively. ``atan(x)`` returns an angle in [−π/2, π/2], including the
endpoints for negative and positive infinity.

``atan2(y, x)`` takes the vertical coordinate first and returns the angle
from the positive x-axis in [−π, π]. On the negative x-axis, the sign of
zero selects the endpoint. For example, ``atan2(+0.0, -1.0)`` returns π
and ``atan2(-0.0, -1.0)`` returns −π. All seven trigonometric functions
take and return ``float<64>`` and propagate NaN. When linking math code by
hand on Unix, put ``-lm`` after the object file.

`Standard library <../index.rst>`__
