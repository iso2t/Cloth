.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Overload resolution
===================

When several functions share a name, Cloth uses the arguments of each call
to choose one declaration.

.. code-block:: text

   fn<int> pick(int n) = 10;
   fn<int> pick(bool flag) = 20;

``pick(0)`` returns 10. Although ``0`` can convert to ``bool``, it matches
``int`` exactly. ``pick(false)`` returns 20 because ``false`` matches ``bool``
exactly.

Which declarations can match?
-----------------------------

The function must be visible. Its type parameters must accept the
explicit and inferred type arguments. Each supplied argument must fit a
parameter, accounting for labels, defaults and variadic groups.
Reference arguments must designate storage of the required type and
mutability.

A `precondition <../guards/Preconditions.rst>`_ cannot distinguish two
signatures. A failed precondition never selects another overload.

Choosing between matches
------------------------

1. Prefer a declaration that binds the arguments directly over one that
   collects individual values into a variadic array.
2. Compare the total cost across all arguments. An exact match costs zero,
   an assignable conversion costs one, and adapting an integer literal to
   another integer type costs two. A generic declaration adds two to the
   total. The lowest total wins.
3. If the best matches tie and expect the same types at the supplied
   positions, prefer the declaration with fewer parameters. Otherwise a
   tie is ambiguous.

For example, if ``read(int n)`` and ``read(int n, int base ?: 10)`` are
both available, ``read(3)`` selects the first declaration. A call with
two integers can only select the second.

Ambiguous calls
---------------

.. code-block:: text

   fn store(int<8> n) {}
   fn store(int<16> n) {}

The call ``store(1)`` is ambiguous. The literal can adapt to either width at
the same cost. Write ``store(1 -> int<16>)`` to choose the second overload.
Cloth rejects a call if no declaration matches or if two or more declarations
tie for the best match.

Selection by argument type and `method dispatch
<../objects/Methods.rst>`_ are separate. An override can change which
body runs for the selected method.

`Functions <index.rst>`__
