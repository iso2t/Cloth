.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Guards
======

In ``return 100 / n |n != 0|;``, a zero divisor skips the return and
execution continues at the next statement. Put the same guard on a function
declaration and passing zero is an error. The position of a guard determines
when Cloth checks it and what happens if it fails.

.. list-table::
   :header-rows: 1

   * - Form
     - Checked
     - On failure
   * - `Function or method <Preconditions.rst>`_
     - After arguments are ready, before the body
     - Report a failed precondition.
   * - `Class or struct <Invariants.rst>`_
     - After construction and changes to fields or states
     - Report a failed invariant.
   * - `Numeric binding <Constraints.rst>`_
     - On initialization and subsequent writes
     - Reject the out-of-range value.
   * - `Assignment <Assignments.rst>`_
     - Before either side of the assignment
     - Skip the write.
   * - `Loop <Loops.rst>`_
     - Before each entry to the body
     - Continue to the next iteration.
   * - `Jump <Jumps.rst>`_
     - Before a return, break or continue
     - Fall through to the next statement.
   * - `State operation <States.rst>`_
     - Before evaluating the receiver
     - Skip the transition or call.
   * - `Match arm <../control-flow/Patterns.rst>`_
     - After the pattern matches
     - Try the next arm.

For a precondition, invariant or numeric constraint, Cloth reports a
compile-time error if it can prove the violation. A violation detected at
runtime ends the program. Use a guard on the operation itself when skipping
it is an expected outcome.

Writing conditions
------------------

Put one or more conditions between a single pair of pipes. Separate conditions
with commas, as in ``|ready, enabled || force|``. Each condition must produce
a non-nullable ``bool``. Cloth checks each one once, from left to right, and
stops at the first false result. A failed guard leaves the effects of earlier
checks in place. A successful check can make a value available to later
conditions and the guarded code.

.. code-block:: text

   fn<int> first(int[] values, bool enabled, bool force)
       |enabled || force, values::size > 0, values[0] > 0| = values[0];

Here ``enabled || force`` is one condition. The second protects the
index in the third. A call with an empty array and ``enabled`` set to
``true`` fails precondition 2 of 3. Writing ``|a && b|`` gives one
condition, while ``|a, b|`` gives two with separate diagnostic locations.

Only commas at the outer level separate conditions. In
``|valid(x, y), n == |(1, 2)|`` both the call and the comparison keep
their own commas. Empty items, trailing commas and repeated pairs of
pipes are invalid. ``|a||b|`` means ``|a || b|``. A numeric declaration
guard still takes exactly one range, as in ``int n |0..=42| = 0;``.

For a trailing guard, the closing pipe comes immediately before the
statement's ``;`` or a match arm's ``=``. The last eligible top-level pipe
before that closing pipe starts the guard. Earlier infix pipes belong
to the value or pattern. Pipes inside a nested expression and the
prefix of a comparison group like ``n == |(1, 2)`` stay in that expression.

* ``return a|b;`` returns the bitwise OR of ``a`` and ``b``.
* ``return a|b|ready, ok|;`` returns that value when both tests pass.
* ``when READ|WRITE|verbose|=1;`` matches the combined mask and tests
  ``verbose`` before taking the arm.
* ``flags|=mask|ready|;`` applies the compound assignment ``|=`` conditionally.
* ``found||=search()|ready|;`` calls ``search`` only when ``ready`` is
  true and ``found`` is false.

Use parentheses to put a bitwise expression inside a condition, as in
``return value | (bits | mask) == wanted |;``. Logical OR is still ``||``.

`Language reference <../index.rst>`__
