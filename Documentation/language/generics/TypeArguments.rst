.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type arguments
==============

Write type arguments between angle brackets in the same order as
the type parameters. Two uses of a generic type with different type
arguments are distinct types.

.. code-block:: text

   typedef<struct> Pair<A, B> { pub A left, pub B right; }

In ``Pair<int, bool>`` the field ``left`` holds an integer and
``right`` holds a boolean. In ``Pair<bool, int>`` their types are
reversed.

For a `variant <../declarations/Variants.rst>`__, put the type arguments
on the type, as in ``Either<int, string>.Right("Hello")``. A destination
of type ``Either<int, string>`` also supplies both arguments to
``.Right("Hello")``. The matching ``.Right(text)`` arm binds a string.

For a generic function such as `twice <TypeParameters.rst>`_, write
``twice<int<8>>(1)`` to choose the type explicitly. Keep the opening
angle bracket next to the name and the closing one next to the call's
opening parenthesis.

Defaults and placeholders
-------------------------

A default can refer to an earlier type parameter. In this example
``choose<bool>(true, false)`` uses the default ``U = bool``.
``choose<bool, _>(true, n)`` instead infers ``U`` from ``n``.

.. code-block:: text

   fn<U> choose<T, U = T>(T a, U b) = b;
   fn<int<8>> chooseByte(int<8> n) = choose<bool, _>(true, n);

An explicit list can omit trailing parameters that have defaults. Use
a written ``_`` for a position that needs inference. The same distinction
applies to constructor calls such as ``Box<bool, _>::new(...)`` when the
class supplies a matching constructor.

For a variant, omitting a trailing argument gives the same concrete type
as writing its default explicitly. With ``Either<A, B = A>``,
``Either<int>`` and ``Either<int, int>`` can be assigned, compared and
passed to the same generic function.

`Generics <index.rst>`__
