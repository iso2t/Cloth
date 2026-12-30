.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Range loops
===========

A ``for`` loop binds a counter to successive values from a range.
For example, ``for (int i <- 0..3) total += i;`` adds 0, 1 and 2.
Use ``..=`` to include the endpoint.

Integer ranges
--------------

Constructing a range evaluates its start and end once, from left to
right. ``start..end`` excludes the end and ``start..=end`` includes it.
The default loop step adds one. With reversed bounds it skips the body.
For a ``Range<T>``, the counter has type ``T``. Use ``def`` to infer it or
write the exact endpoint type. For example, a ``Range<int<8>>`` takes an
``int<8>`` counter. This rule also applies to floating-point ranges.

An explicit counter type sets the width of literal endpoints. For example,
``for (int<8> n <- (13..16))`` uses eight-bit integers. This applies to
literal ranges in the arms of an ``if`` expression or the fallback of ``?:``,
with or without an explicit step.

.. code-block:: text

   int total = 0;
   for (int n <- 13..16) total += n;

The loop adds 13, 14, and 15. Using ``13..=15`` gives the same sum, 42.

Each ``for`` loop declares its own counter. In ``for (def i <- 2..=n)``,
the first endpoint sets the starting value to 2. If ``n`` is 5, the loop
visits 2, 3, 4, and 5. If ``n`` is less than 2, the loop skips the body.
The `factorial function <../../../Compiler/Stdlib/StandardLibrary/src/std/math.co>`_
uses this behavior to return 1 for both 0 and 1.

Storing a range saves both endpoints and the choice of ``..`` or ``..=``. A
second loop starts at the same value as the first, even if the variable used
to compute that value has changed. In the `stored range example
<../../../Compiler/Tests/Frontend/Driver/Inputs/stored-integer-range-loop.co>`_,
including 16 changes the sum from 42 to 58.

For a nullable range, check ``bounds != null`` before using it as a loop
source, or supply a fallback range with ``?:``. The loop evaluates its
source before it can test a loop guard. See
`Nullable values <../types/Nullable.rst>`_.

Explicit steps
~~~~~~~~~~~~~~

After a numeric range expression, a semicolon introduces an update of the
loop counter. For example, if ``bounds`` holds ``12..=16``, then
``for (int n <- bounds; n += 2)`` visits 12, 14, and 16. With
``using std::range;``, the call ``std::range(12, 16, inclusive = true)``
can supply the same loop bounds. The loop evaluates its source once before
iteration.

A step updates only the loop counter. Put `grouped updates
<../bindings/MultipleAssignment.rst#grouped-updates>`_ in the body. For example,
``for (int n <- 2..=16; n **= 2)`` visits 2, 4 and 16. Starting at 1
would leave the counter unchanged and trigger the progress check.

The step runs after the body, on ``continue``, or when a loop guard fails.
It uses the current counter value.
An empty range skips the step, as does a ``break`` or ``return`` from the body.

To count down, start at the upper bound and choose a step that decreases the
counter. Compare the order of the first two loops. All eight loops yield the
same sum, 42.

.. list-table::
   :header-rows: 1

   * - Example
     - Range and step
     - Values visited
   * - `Increment <../../../Compiler/Tests/Frontend/Driver/Inputs/increment-integer-range-loop.co>`_
     - ``13..=15; n++``
     - 13, 14, 15
   * - `Decrement <../../../Compiler/Tests/Frontend/Driver/Inputs/decrement-integer-range-loop.co>`_
     - ``15..=13; n--``
     - 15, 14, 13
   * - `Addition <../../../Compiler/Tests/Frontend/Driver/Inputs/additive-integer-range-loop.co>`_
     - ``12..=16; n += 2``
     - 12, 14, 16
   * - `Subtraction <../../../Compiler/Tests/Frontend/Driver/Inputs/subtractive-integer-range-loop.co>`_
     - ``16..=12; n -= 2``
     - 16, 14, 12
   * - `Multiplication <../../../Compiler/Tests/Frontend/Driver/Inputs/multiplicative-integer-range-loop.co>`_
     - ``6..=24; n *= 2``
     - 6, 12, 24
   * - `Division <../../../Compiler/Tests/Frontend/Driver/Inputs/division-integer-range-loop.co>`_
     - ``24..=6; n /= 2``
     - 24, 12, 6
   * - `Remainder <../../../Compiler/Tests/Frontend/Driver/Inputs/remainder-integer-range-loop.co>`_
     - ``35..=7; n %= 14``
     - 35, 7 (the body breaks at 7)
   * - `Assignment <../../../Compiler/Tests/Frontend/Driver/Inputs/assignment-integer-range-loop.co>`_
     - ``32..=2; n = n / 4``
     - 32, 8, 2

With ``n--``, the half-open range ``15..13`` visits 15 and 14. An
explicit step can also point away from the written end. If the body
leaves the counter alone, ``3..=1; n++`` visits 3 once and
``1..=3; n--`` visits 1 once.

For a compound step, the loop reads the counter, evaluates the right
operand once, and then applies the operation. An operand context can
supply a numeric endpoint or step amount. The usual overflow checks
apply to built-in arithmetic on that amount. If a binary overload
computes the next counter, the loop uses its result just as it would
for an assignment.

Bitwise steps accept ``&=``, ``|=``, ``^=``, ``<<=`` and ``>>=``. For example,
``8..1; n >>= 1`` visits 8, 4 and 2. A signed step can change direction
between iterations. Subtracting a negative step increases the counter.

Division truncates toward zero. A nonzero remainder has the sign of the
counter. Both operations raise an integer division error for a zero divisor
or the minimum signed value with divisor -1.

With ``n = expression``, the loop evaluates the expression once and uses
its value as the next counter. Arithmetic in that expression follows the
ordinary integer rules. Assigning ``n + 1`` at the signed maximum wraps
to the signed minimum. The loop continues if that value is in range.

Stopping conditions
~~~~~~~~~~~~~~~~~~~

The loop exits when the new counter leaves the captured bounds. Built-in
increment, decrement, addition, subtraction, and multiplication also end
the loop if the step would exceed the counter type's limits. With the counter unchanged
in the body, both the default step and ``n++`` visit ``usize::max..=usize::max``
once. A loop with ``n--`` visits ``usize::min..=usize::min`` once.

An update that leaves an in-range counter unchanged reports
``Cloth runtime error: range counter update made no progress``. In the
remainder example, taking one more step at 7 would produce 7 again.
Multiplication by zero can move a nonzero counter to zero. If zero is
in range, the body runs there and another multiplication leaves it unchanged.
For the runtime sources to link with these loops, see `Runtime dependencies
<../../compiler/driver/Linking.rst#runtime-dependencies>`_.

Floating-point ranges
---------------------

A floating-point range loop rounds the counter to its endpoint type at
each step. The default step adds one. An explicit step can be fractional
and can traverse the bounds in either direction.

.. code-block:: text

   int visits = 0;
   for (float n <- 0.0..=1.0; n += 0.25) visits++;

This loop visits 0.0, 0.25, 0.5, 0.75, and 1.0. Changing the bounds to
``0.0..1.0`` gives four visits. With a stored ``Range<float>``, the loop
reads the current endpoints and inclusion flag once, before the first iteration.

The endpoints and the right operand of an explicit step must be finite.
The loop exits when the rounded result of the update falls outside the
bounds, including when arithmetic on finite operands produces infinity
or NaN. If the result equals the current counter and would start another
iteration, the runtime reports ``range counter update made no progress``.
For example, adding one to 16777216.0 rounds back to 16777216.0 in a
``float<32>`` counter.

See `Iteration <Iteration.rst>`_ for arrays and collections and
`Loop guards <../guards/Loops.rst>`_ for conditional execution.

`Control flow <index.rst>`__
