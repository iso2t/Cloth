.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Imports
=======

An import makes declarations from another file available by a shorter name.
Put ``using`` directives before the first declaration in your file. You can
also use a `qualified name <NameResolution.rst#fully-qualified-names>`_
without an import.

The examples below use the `three files in the namespace example
<Namespaces.rst#one-namespace-across-files>`__. The entry file is
``src/main.co``. The functions ``add`` and ``twice`` live in
``src/math/math.co``, and ``subtract`` lives in ``src/foo/bar.co``.

Importing a module
------------------

Cloth resolves a dotted module path from the directory of the entry file. For
example, ``math.math`` names ``src/math/math.co`` or ``src/math/math.clib``.
If both files exist, the import is ambiguous. If neither exists, Cloth checks
the configured standard library.

Imports in other project files start in the same directory. Moving the entry
file to ``src/main/main.co`` changes the starting point for all of them. Now
Cloth looks for ``math.math`` under ``src/main/math/``.

The last part of a whole-module path becomes the qualifier. With
``using math.math;`` you can call ``math::program::add(1, 3)``. Two modules
imported in full need distinct qualifiers. Use an `alias <Aliases.rst>`__ if
their filenames match. A local binding takes precedence when you access a data
provider or call a state method.

You can also select names declared at file scope. For example,
``using math.math: program;`` imports the public namespace itself. The import
``using samples.Tools: LIMIT;`` brings the constant ``LIMIT`` directly into
scope. Write ``: *`` to select all public declarations at file scope.

Importing from a namespace
--------------------------

Everything before the last ``::`` names the namespace. Use ``::`` between
nested namespace names and ``.`` between parts of the file path. For example,
``using geometry::grid::lib.Points: Point;`` selects ``geometry::grid::Point``
from ``lib/Points.co``. Omit the selection or use ``: *`` to import every
public member of that namespace in the file.

.. list-table::
   :header-rows: 1

   * - Import in ``src/main.co``
     - Members available from ``src/math/math.co``
   * - ``using program::math.math: add;``
     - ``program::add``
   * - ``using program::math.math: add, twice;``
     - ``program::add`` and ``program::twice``
   * - ``using program::math.math;`` or ``using program::math.math: *;``
     - Every public member of ``program`` in that file

You can enclose a list of names in braces. The following import selects
the same names as ``using program::math.math: add, twice;``.

.. code-block:: text

   using program::math.math: {
       add,
       twice
   };

Include at least one name and put commas only between names. A trailing
comma is invalid, even on a multiline list. Keep the semicolon after
the closing brace. The same rules apply to aliases and ``pub using``.
Write the wildcard as ``: *`` without braces.

A wildcard only opens the selected namespace in one file. If ``math/math.co``
also declares ``namespace stats``, import those members separately with
``using stats::math.math;``. Likewise, ``using program::math.math;`` leaves
out ``program::subtract`` because that function lives in ``foo/bar.co``.

With ``using program::math.math: add;`` and
``using program::foo.bar: subtract;`` in the same file, you can call
``program::add`` and ``program::subtract``. Add ``using namespace program;``
to call them as ``add(1, 3)`` and ``subtract(5, 2)``. Opening the namespace
keeps the original selections. To call ``twice(3)`` too, include ``twice`` in
the first import.

If two selections bind different declarations to the same qualified name,
or opening a namespace brings a name into conflict at file scope, the
compiler reports ``C3104``. Listing the same source name twice in one
selection reports ``C2010``, even with different aliases.

Grouping files
--------------

When several files share a namespace, write the prefix once. Each entry
works like a separate import and can have its own alias and selection.

.. code-block:: text

   using std::{
       console: println,
       math: { PI, root = sqrt },
       fs = paths,
       collections: List
   };

This gives you ``std::println``, ``std::PI``, ``std::root``, ``std::List``
and the public members of ``std::paths`` through ``fs::``. A comma at the
outer level starts a new file. Use braces around multiple names from
one file. Both lists require at least one entry and reject a trailing
comma. Put one semicolon after the group.

For example, ``using program::{ math.math: add, foo.bar: subtract };``
imports both arithmetic functions in one statement. A nested namespace works
too, as in ``using geometry::grid::{ lib.Points: Point };``.

Public imports
--------------

Use ``pub using`` to re-export declarations. For example, to let clients
import ``add`` from ``Arithmetic.co``, put this line in ``src/Arithmetic.co``.

.. code-block:: text

   // src/Arithmetic.co
   pub using program::math.math: add;

Code in ``Arithmetic.co`` can call ``program::add(1, 3)``. A client that
imports ``using Arithmetic;`` can call ``Arithmetic::add(1, 3)``. Use
``: *`` to publish all public members of the selected scope. Re-exported
declarations retain their type identity, overloads, and parameter defaults.

Both kinds of alias stay local to the file. For example,
``pub using calc = program::math.math: sum = add;`` lets ``Arithmetic.co``
call ``calc::sum(1, 3)``. Its clients still call ``Arithmetic::add(1, 3)``.
In a public group, every file needs an explicit selection, as in
``pub using program::{ math.math: *, foo.bar: subtract };``.

A leading ``::`` selects a namespace declared in the current file. For
example, putting ``pub using ::program: add;`` before the namespace block
in ``math/math.co`` also exports ``add`` at file level. A client with
``using math.math;`` can then call ``math::add(1, 3)``.

Standard library components
---------------------------

For ``std``, the compiler looks up the file under ``std/`` in the configured
standard library. For example, ``using std::math;`` selects ``std/math.co``.
That file declares ``namespace std``, so its public members
include ``std::sqrt`` and ``std::PI``. To import just ``sqrt``, write
``using std::math: sqrt;`` and call ``std::sqrt(9.0)``. Adding
``using namespace std;`` also lets you call ``sqrt(9.0)`` directly.

You can call ``std::console#input()`` directly. To use the shorter
``std::input()``, import ``std::console`` or select ``input`` from it.
Standard library components resolve their own imports from the selected
library root. A project can therefore use its own ``math.co`` alongside
``std::math``. See the
`standard library guide <../../stdlib/index.rst>`_.

Standard library prelude
~~~~~~~~~~~~~~~~~~~~~~~~

A prelude makes common names available without an explicit import. The shipped
``std/prelude.co`` imports ``Number`` and ``Constrained`` from
``std::numeric`` and ``Range`` from ``std::range``. It opens ``std``, so you
can write ``Range<int>`` or ``T: Number`` in any file.

Cloth uses the public declarations and public names in scope in the selected
library’s ``std/prelude.co``, if present. Local declarations and explicit
imports take precedence. See the `prelude source
<../../../Compiler/Stdlib/StandardLibrary/src/std/prelude.co>`_.

`Names <index.rst>`__
