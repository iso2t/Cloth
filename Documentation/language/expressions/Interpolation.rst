.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

String interpolation
====================

An interpolated string starts with ``#"``. Each pair of braces encloses a
Cloth expression. Double a brace in the surrounding text to include it
literally. In ``#"{{{count}}}"``, the formatted count has a brace on each
side. For formatting a user-defined value, see `Data providers
<../objects/DataProviders.rst>`_. Use `std::format
<../../stdlib/format/index.rst>`_ for precision and field widths.

Adjacent string literals form one string. Spaces, line breaks, and comments
between the fragments add no text. A double-quoted fragment immediately
following an interpolated fragment continues the interpolation. For example,
this function returns ``Hello Ada! It is Thursday.`` for ``"Ada"`` and
``"Thursday"``.

.. code-block:: text

   fn<string> greeting(string name, string day) =
       #"Hello {name}! "
       "It is {day}.";

A raw fragment keeps its braces and backslashes literally. A comma starts
a new argument with its own quoting rules. To concatenate string expressions,
use ``+``, as in ``"Hello " + name``.

`Expressions <index.rst>`__
