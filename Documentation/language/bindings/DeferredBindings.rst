.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Deferred bindings
=================

A deferred binding runs its initializer each time you read the name.
Declaring it runs no code. Write an explicit type and put the computation in
a block. The binding is read-only even when you use ``=``.

.. code-block:: text

   fn<int> reads() {
       int count = 0;
       int next = { count++; return count; };
       int a := next;
       int b := next;
       return a + b;
   }

``reads()`` returns 3. The declaration of ``next`` leaves ``count`` at zero.
Reading ``next`` for ``a`` increments ``count`` to 1. Reading it for ``b``
runs the same block again and increments ``count`` to 2.

A block can return several values. In
``int n, bool ok = { return 1, true; };``, reading ``n`` runs the block and
takes the first result. Reading ``ok`` runs it again and takes the second.
Changes to variables outside the block take effect on every read.

The first semicolon ends the ``return``. The second ends the declaration.
Braces around field values, as in ``Point origin := {0, 0};``, form a struct
literal.

`Bindings <index.rst>`__
