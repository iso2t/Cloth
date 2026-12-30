.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Name resolution
===============

Inside a function or method, Cloth looks for a local binding or parameter
before it looks for a member or a file-level declaration.

Use ``self.field`` for a field shadowed by a parameter. A local
declaration or an explicit import also takes precedence over a name
from the `standard library prelude <Imports.rst#standard-library-prelude>`_.

Fully qualified names
---------------------

Use ``#`` after a file path to select a public function, type or
constant directly. For example, ``std::console#println(7)`` prints ``7``
without a header import. With the files in
`One namespace across files <Namespaces.rst#one-namespace-across-files>`_,
this version of ``main`` prints ``4`` and ``3``.

.. code-block:: text

   pub fn main() {
       std::console#println(program::math.math#add(1, 3));
       std::console#println(program::foo.bar#subtract(5, 2));
   }

In ``program::math.math#add``, ``program`` is the namespace, ``math.math``
selects ``math/math.co``, and ``add`` names the function. For a public
declaration at file scope, use just the module path before ``#``, as in
``lib.Raw#WIDTH``.

A dot after the selected name accesses a member. For example,
``std::random#Random.seeded(42)`` selects the ``Random`` type in
``std/random.co`` and calls its ``seeded`` function. The same type can
appear in a signature. A constant such as ``std::math#PI`` can appear
in another constant's initializer.

.. code-block:: text

   const float<64> TAU = std::math#PI * 2.0;

   fn<std::random#Random> make() = std::random#Random.seeded(42);

The same rule applies to generic types and their arguments. For example,
``std::collections#List<std::random#Random>`` names the same type as
``std::List<std::Random>`` after importing both components.

Local names cannot redirect an explicit file path. For example,
``app::Tools#answer()`` selects ``answer`` from the ``app`` namespace in
``Tools.co`` even when ``app::Tools`` is a visible type.
``app::Tools.answer()`` calls the function on that type.

A fully qualified name introduces no shorter names. Two files can supply
functions with the same name without creating a conflict. After
``using program::math.math: add;``, you can still write
``program::math.math#twice(3)``. To use ``program::twice(3)``, include
``twice`` in the selection.

`Names <index.rst>`__
