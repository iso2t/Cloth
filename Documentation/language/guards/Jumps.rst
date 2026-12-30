.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Jump guards
===========

Put the guard before the semicolon of a ``return``, ``break`` or
``continue`` statement. The jump takes effect only if every condition
passes. The first false result skips any remaining tests and falls
through to the next statement. Earlier effects remain.

.. code-block:: text

   fn<int> divide(int? divisor) {
       return 84 / divisor |divisor != null, divisor != 0|;
       return 0;
   }

The guard runs **before** the return expression. If ``divisor`` is null,
Cloth skips the second check as well as the division. If it's zero, the
second check skips the division. Either way, ``divide`` returns 0. For 2,
both checks pass and the function returns 42.

A single guard covers the entire result list. In
``return low(), high() |ready, valid|;``, neither call runs if either check
fails. In a function with no results, write ``return |done|;``. See
`Assignment guards <Assignments.rst>`_ and `State guards <States.rst>`_ for
the same syntax on other statements.

.. code-block:: text

   fn<int> sumUntilNegative(int?[] values) {
       int total = 0;
       for (int? n <- values) {
           continue |n == null|;
           break |n < 0|;
           total += n;
       }
       return total;
   }

Given ``[null, 40, 2, -1, 3]``, the loop skips the missing value, adds 40
and 2, then stops at -1. When the ``continue`` guard fails, the following
statements know that ``n`` is present. When the ``break`` guard fails,
execution reaches the addition in the same iteration.

Spaces around and inside the pipes are optional. In both
``return a | b |enabled|;`` and ``return a|b| enabled |;``, the first
pipe combines the values and the last pair guards the return.
A jump such as ``break |ready, done || cancelled|;`` has two conditions.

The usual jump rules still apply. A guarded ``break`` or ``continue``
requires an enclosing loop even when the guard is always false. If a
guarded ``return`` can fall through, a function that declares results must
still supply them on every path that reaches the end.

`Guards <index.rst>`__
