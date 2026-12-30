.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Interfaces
==========

An interface names a set of operations. A class that lists the
interface in its header must implement each required method. It can
inherit an implementation that the interface supplies by default.

.. code-block:: text

   typedef<interface> Reading {
       pub mt<int> read();
       pub mt<int> twice() = default (read() * 2);
   }

   typedef<class> Gauge(int value) : Reading {
       pub mt<int> read() = value;
   }

   fn<int> measure(Reading item) = item.twice();

A ``Gauge`` can supply the ``Reading`` parameter. Its ``read`` method
returns the stored integer. The inherited ``twice`` method doubles it.

A required method ends with a semicolon. A default body starts with
``= default``. Put an expression in parentheses and end it with a
semicolon, or supply a block ending with its closing brace.

See `Method dispatch <../objects/Dispatch.rst>`_ for competing defaults
and `Preconditions <../guards/Preconditions.rst>`_ for inherited guards.

`Declarations <index.rst>`__
