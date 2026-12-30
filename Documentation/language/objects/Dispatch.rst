.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Method dispatch
===============

Overload resolution selects a signature using the static type of the
receiver and the supplied arguments. For a virtual or interface method,
the class of the actual instance selects the body.

.. code-block:: text

   typedef<interface> Reading {
       pub mt<int> read() = default (7);
   }

   typedef<class> Gauge : Reading {
       pub override mt<int> read() = 42;
   }

   fn<int> measure(Reading item) = item.read();

When ``measure`` takes a ``Gauge``, ``item.read()`` selects the override
in ``Gauge``. A class can use ``pub virtual mt`` to let derived classes
override a method in the same way.

The interface used at the call site supplies argument labels and omitted
defaults. The instance supplies the selected method body. Two inheritance
paths to the same default can share it. If two independent interfaces
supply competing defaults for the same method, the class must choose a
body with ``pub override mt``.

An interface or virtual method can declare a
`precondition <../guards/Preconditions.rst>`_.
The selected implementation checks that condition on entry, even when
called directly through the class. Write the guard once on the original
declaration and omit it on overrides.

For qualified calls through active states, see
`State methods <../states/Methods.rst>`_.

`Objects <index.rst>`__
