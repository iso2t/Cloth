.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Conditionals
============

Write the condition of an ``if`` in parentheses. It must have type ``bool``.
Cloth tests each ``if`` and ``else if`` in order, then runs the first branch
whose condition is true. If all are false, it runs the final ``else`` if there
is one.

A branch can be a braced block or a single statement. A single statement keeps
its terminator, as in ``if (ready) start(); else stop();``. Each ``else``
pairs with the nearest unmatched ``if``. You can write ``if (n == 5) break;``
or use a `jump guard <../guards/Jumps.rst>`_ and write ``break |n == 5|;``.

When an ``if`` supplies a value, give it an ``else`` branch. The last
expression in the selected branch supplies its result. A ``return``
inside a branch leaves the enclosing function immediately, even when
the conditional is part of a larger expression.

.. code-block:: text

   fn<int> choose(bool flag) { return if (flag) 42 else 7; }

An unbraced value arm supplies one expression. In
``pair(if (ready) 4 else 2, 3)``, the call always receives two arguments.
Use braced arms for multiple results, with a semicolon inside each arm.

.. code-block:: text

   fn<int, int> choosePair(bool ready) = if (ready) { 4, 3; } else { 2, 1; };

Cloth evaluates only the selected branch. In ``if (n == 0) 0 else 100 / n``,
the division never runs when ``n`` is zero.

`Control flow <index.rst>`__
