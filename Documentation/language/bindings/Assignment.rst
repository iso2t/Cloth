.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Assignment and updates
======================

Write ``destination = expression;`` to replace the value of a variable, field,
array element or other writable location. With one destination, Cloth selects
the location before it evaluates the right side. In ``items[i] = next();``, a
change to ``i`` inside ``next`` cannot redirect the write.

.. code-block:: text

   fn<int> countDown(int remaining) {
       remaining -= 2;
       remaining--;
       return remaining;
   }

``countDown(10)`` first subtracts 2, then decrements ``remaining`` by 1. It
returns 7. Each update is a statement. You cannot reassign an immutable
binding declared with ``:=``.

A mutable numeric local also accepts ``+=``, ``-=``, ``*=``, ``/=``,
``%=``, ``**=``, and standalone ``++`` or ``--``. Integers also accept ``&=``,
``|=``, ``^=``, ``<<=``, and ``>>=`` for
`bitwise operations <../operators/Bitwise.rst>`_.

For conditional writes see `Short-circuit assignment
<ConditionalAssignment.rst>`_ and `Assignment guards
<../guards/Assignments.rst>`_. For operators declared by a type, see
`Overloaded updates <../operators/Overloading.rst#evaluation-and-updates>`_.

`Bindings <index.rst>`__
