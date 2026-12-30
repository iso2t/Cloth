.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Loop guards
===========

Put an optional guard immediately before the loop body.
It follows the closing ``)`` of a ``for`` or ``while`` header, or the
``do`` keyword. The body can be a block or a single statement. Both
``while (more) | ready | work();`` and ``while(more)|ready|work();``
apply the same filter.

Each time the loop would enter the body, Cloth checks the comma-separated
``bool`` conditions from left to right. The body runs if they all pass.
The first false result skips the remaining conditions and acts exactly
like ``continue``.

* A range loop runs its step, including any explicit counter update.
* An array or collection loop advances to the next captured element.
* A ``while`` loop checks its condition again. If the condition is false,
  the loop exits without evaluating the guard.
* A ``do`` loop checks its trailing ``while`` condition. The guard can skip
  the very first body execution.

The ``for`` binding is in scope in the guard. A successful null check
lets later conditions and the body read the payload of a stable nullable
binding.

.. code-block:: text

   fn<int> sumPositive(int?[] values) {
       int total = 0;
       for (int? n <- values) |n != null, n > 0| total += n;
       return total;
   }

Given ``[null, -1, 40, 2]``, this function returns 42. An empty array
skips both the guard and the body.

For ``while`` and ``do``, consider what advances the loop when the guard
fails. If only the body can change the condition or guard, the loop
can run forever. In this example the condition advances ``n`` on every
check, even when the guard skips the body.

.. code-block:: text

   fn<bool> advance(int& n) {
       n++;
       return n <= 5;
   }

   fn<int> sumEven() {
       int n = 0;
       int total = 0;
       while (advance(n)) |n % 2 == 0| total += n;
       return total;
   }

   fn<int> sumOdd() {
       int n = 0;
       int total = 0;
       do |n % 2 != 0| {
           total += n;
       } while (advance(n));
       return total;
   }

``sumEven()`` adds 2 and 4. In ``sumOdd()`` the guard first sees 0 and
skips straight to ``advance(n)``. The body then adds 1, 3, and 5.

`Guards <index.rst>`__
