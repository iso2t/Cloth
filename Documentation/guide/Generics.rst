.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Reuse a function for different types
====================================

A missing badge number should default to 1. A missing name should default to
``"Guest"``. Both decisions follow the same rule, even though one gives us
an integer and the other a string.

.. code-block:: text

   using std::console;

   fn<T> present<T>(T? value, T fallback) = value ?: fallback;

   pub fn main() {
       int? number := null;
       string? name := "Ada";
       std::println(present<int>(number, 1));
       std::println(present<string>(name, "Guest"));
   }

Run ``shuttle run hello``. You get ``1`` because ``number`` is ``null``, then
``Ada`` because ``name`` already has a value.

The ``<T>`` after ``present`` declares a *type parameter*. To read the first
call, substitute ``int`` for ``T`` everywhere in the declaration. The first
parameter takes ``int?``, the fallback takes ``int`` and the function returns
``int``. For the second call those types become ``string?``, ``string`` and
``string``.

Try changing ``"Ada"`` to ``""``. An empty string is present, so the second
line is blank. The library function `unwrapOr <../stdlib/values/index.rst>`__
makes the same choice. See `type parameters
<../language/generics/TypeParameters.rst>`__ to write your own generic
functions.

`Next — Put the badge printer in a module <Project.rst>`__

`The Cloth guide <index.rst>`__
