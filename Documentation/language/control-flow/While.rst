.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

While and do loops
==================

A ``while`` loop tests its condition before each iteration. A ``do``
loop starts its first iteration before testing the condition, then
repeats while it is true. Both forms take a ``bool`` condition in parentheses
and accept a single statement or a braced block. End the trailing condition
of a ``do`` loop with a semicolon. Use ``{}`` for an empty loop body.

.. code-block:: text

   int count = 0;
   while (false) count++;
   do { count++; } while (false);

The first loop leaves ``count`` at zero. The second increments it once.
A ``return`` from the body leaves the function immediately and skips the
next condition check.

Apply a `loop guard <../guards/Loops.rst>`_ to filter individual
iterations. A false guard skips the body even on the first iteration
of a ``do`` loop.

`Control flow <index.rst>`__
