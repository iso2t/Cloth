.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Keywords
========

You can't use a reserved word such as ``return`` to name a variable,
function or type.

* `Declarations <../declarations/index.rst>`_ use ``typedef``, ``class``,
  ``struct``, ``enum`` and ``interface``. ``pub`` controls
  `visibility <../names/Visibility.rst>`_.
* `Imports <../names/Imports.rst>`_ begin with ``using``.
* `Bindings <../bindings/Variables.rst>`_ use ``def``, ``const`` and
  ``final`` in different declaration forms.
* The `default expression <../expressions/Defaults.rst>`__
  uses the expected type to choose a value. In a
  `variant declaration <../declarations/Variants.rst#choosing-a-default>`__,
  ``default`` marks the case that supplies that value.
* `Functions <../functions/index.rst>`_ use ``fn`` and ``return``.
  `Methods <../objects/Methods.rst>`_ use ``mt``, ``self``, ``virtual``,
  ``override`` and ``default``. ``new`` selects a constructor.
* `States <../states/index.rst>`_ use ``state``, ``default`` and ``init``.
  The ``is`` operator tests a state or type.
* `Types <../types/index.rst>`_ include ``bool``, ``char``, ``string``,
  ``int``, ``unsigned``, ``float``, ``isize``, ``usize``, ``typeinfo``
  and ``void``. The literals ``true``, ``false`` and ``null`` are reserved.
* `Control flow <../control-flow/index.rst>`_ uses ``if``, ``else``,
  ``for``, ``while``, ``do``, ``break`` and ``continue``.
* ``operator`` declares an `overload
  <../operators/Overloading.rst>`_.
  ``interop`` introduces a `native binding or block <../interop/index.rst>`__.
  In an operator declaration, ``foreach`` defines
  `iteration <../control-flow/Iteration.rst#collection-iteration>`__.

The word ``mod`` is reserved. Use ``%`` for a remainder.

Contextual words
----------------

``namespace``, ``when``, ``variant``, ``auto`` and ``intrinsic`` act as keywords only in
the following contexts. Elsewhere you can use them as names.

* ``namespace`` groups declarations or `opens a namespace <../names/Namespaces.rst>`__.
* ``when`` begins a `match arm <../control-flow/Match.rst>`__.
* ``variant`` in ``typedef<variant>`` declares a
  `variant type <../declarations/Variants.rst>`__.
* ``auto`` in ``int<auto>`` or ``float<auto>`` takes a width from
  the other operand of an `operator <../operators/Overloading.rst#operand-contexts>`__.
* ``intrinsic`` binds a `library declaration <../../internals/frontend/Library.rst>`__
  to a compiler operation. An ordinary application cannot add one.

``C`` and ``ASM`` select a language inside ``interop<...>``. Register
names, ``flags`` and ``memory`` have special meaning inside an
`assembly binding list <../interop/Registers.rst>`__. You can still
use all of these names for ordinary Cloth declarations.

``error`` is an ordinary identifier. For example,
``fn<int> error(int code) = code;`` is a valid declaration.

`Lexical <index.rst>`__
