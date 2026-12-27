.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Namespaces and imports
======================

A namespace groups declarations under a name such as ``program``. Each file
chooses which other files supply the namespace members it uses. Put ``using``
directives in the file header, before the first declaration.

Write the namespace first, then ``::`` and the file path without its extension.
For example, ``using program::Tools: add;`` selects ``add`` from ``namespace program``
in ``Tools.co``. Call it as ``program::add``. The same order applies to the
standard library, as in ``using std::console: println;``.

One namespace across files
--------------------------

Suppose the entry is ``src/main.co`` and two files declare ``namespace program``.
Each file owns the declarations in its block. Mark a member ``pub`` to make it
available to other files.

.. code-block:: text

   // src/math/math.co
   namespace program {
       pub fn<int> add(int x, int y) = x + y;
       pub fn<int> twice(int x) = add(x, x);
   }

.. code-block:: text

   // src/foo/bar.co
   namespace program {
       pub fn<int> subtract(int x, int y) = x - y;
   }

Import from each file to call its functions through a short namespace name.

.. code-block:: text

   // src/main.co
   using program::math.math: add;
   using program::foo.bar: subtract;
   using std::console;

   pub fn main() {
       std::println(program::add(1, 3));
       std::println(program::subtract(5, 2));
   }

This prints ``4`` and then ``3``. In the first import, ``program`` names the
namespace, ``math.math`` selects ``math/math.co``, and ``: add`` selects its
public ``add`` overloads. The second import makes
``subtract`` available through the same ``program::`` qualifier in ``main.co``.

Fully qualified names
---------------------

Use ``#`` to select a public function, type or constant directly from a
file. Everything before ``#`` is the same path you would write in a
``using`` directive. No header import is required. With the files above,
this version of ``src/main.co`` also prints ``4`` and ``3``.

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
``twice`` in the selection. See the
`runnable example <../../../Compiler/Tests/Frontend/Driver/qualified-names.co>`_
and the `qualified call tests <../../../Compiler/Tests/Frontend/Driver/fully-qualified-calls.test>`_.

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

The wildcard applies to one namespace in one file. If ``math/math.co``
also declares ``namespace stats``, its members have their own import,
``using stats::math.math;``. Calling ``program::subtract`` still requires
an import from ``foo.bar``. Each consuming file has its own imports.

Add ``using namespace program;`` to the header of the example to call
``add(1, 3)`` and ``subtract(5, 2)`` directly. Both ``add`` and
``program::add`` name the same function. Opening the namespace keeps the
selection from each import. To call ``twice(3)`` too, include ``twice``
in the import from ``math.math``.

If two selections bind different declarations to the same qualified name,
or opening a namespace brings a name into conflict at file scope, the
compiler reports ``C3104``. Listing the same source name twice in one
selection reports ``C2010``, even with different aliases. See the
`namespace selection tests
<../../../Compiler/Tests/Frontend/Semantic/namespace-selections.test>`_.

Import aliases
--------------

Write ``using fs = std::paths;`` to use ``fs::Path`` and ``fs::pathOf`` in
this file. The alias is optional. Writing ``using std::paths;`` still gives
you ``std::Path`` and ``std::pathOf``.

Here ``Path`` describes a route and ``fs::Path`` describes a filesystem path.
The second import selects just ``println`` from the console component.

.. code-block:: text

   using fs = std::paths;
   using io = std::console: println;

   typedef<struct> Path {
       pub string name;
   }

   fn<fs::Path> outputFile(Path route, fs::Path directory) =
       directory.join(route.name);

   pub fn main() {
       Path route = {"home"};
       io::println(outputFile(route, fs::pathOf("routes")).spelling);
   }

This prints ``routes/home``. To limit the first import to the two names
used here, write ``using fs = std::paths: Path, pathOf;``. Omitting the
selection or writing ``: *`` gives access to all public names in the
selected scope. You can open an alias with ``using namespace fs;`` to make
its selected names available directly. In this example that would conflict
with the local ``Path``.

An alias replaces the whole qualifier. For example,
``using grid = geometry::grid::lib.Points: Point;`` gives you ``grid::Point``.
For a module's file-level declarations, ``using tools = samples.Tools: LIMIT;``
gives you ``tools::LIMIT``. Repeating an alias for the same path combines
the selections. Reusing it for a different path or a file-level declaration
reports ``C3104``.

You can combine aliased and ordinary imports. Each controls its own names,
and ``fs::Path``, ``std::Path`` and ``std::paths#Path`` all refer to the same
type when both imports are present. An alias never changes the file lookup
before ``#``. See the `runnable example
<../../../Compiler/Tests/Frontend/Driver/import-aliases.co>`_ and
`alias tests <../../../Compiler/Tests/Frontend/Semantic/import-aliases.test>`_.

Renaming a selection
--------------------

Write ``local = original`` inside the selection to rename one declaration.
Here the import binds ``std::FilePath`` and ``std::pathOf``. Opening ``std``
leaves the short name ``Path`` available for the route.

.. code-block:: text

   using std::paths: { FilePath = Path, pathOf };
   using namespace std;

   typedef<struct> Path { pub string name; }

   fn<FilePath> outputFile(Path route, FilePath directory) =
       directory.join(route.name);

A rename binds only the local spelling. It preserves the type's identity
or the function's full set of public overloads and parameter defaults.
You can combine both kinds of alias. For example,
``using fs = std::paths: FilePath = Path;`` gives you ``fs::FilePath``.
The original type is still available as ``std::paths#Path``.
To select the same declaration under two names, use separate imports.
The wildcard ``*`` cannot be renamed.

Opening selected names
----------------------

Select just the names you want to use without a qualifier. This example
keeps ``fs::Path`` qualified and makes ``pathOf`` available both ways.

.. code-block:: text

   using fs = std::paths;
   using namespace fs: pathOf;

   fn<fs::Path> defaultDirectory() = pathOf("routes");

An opening uses the names visible through the qualifier after the file's
imports have been resolved. The two directives above can appear in either
order. If the first selects only ``Path``, the second reports ``C3102``.
Add ``pathOf`` to the first selection to make the opening valid.

Use ``using namespace fs: { FilePath = Path, pathOf };`` to give the
type a short name while keeping ``fs::Path``. If the import already
renamed ``Path`` to ``FilePath``, select ``FilePath`` in the opening.
Both ``using namespace fs;`` and ``using namespace fs: *;`` open every
visible member.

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

Use dotted paths to select files in subdirectories. For example,
``using program::{ math.math: add, foo.bar: subtract };`` replaces
the first two imports in ``src/main.co`` above. A nested namespace
works too, as in ``using geometry::grid::{ lib.Points: Point };``. See the
`runnable group example <../../../Compiler/Tests/Frontend/Driver/import-groups.co>`_
and the `grouped and separate import tests
<../../../Compiler/Tests/Frontend/Semantic/import-groups.test>`_.

Namespace blocks
----------------

Use ``::`` to nest namespaces. These two blocks in the same file contribute
to the same ``geometry::grid`` scope.

.. code-block:: text

   namespace geometry::grid {
       const int STEP = 2;
   }

   namespace geometry {
       namespace grid {
           pub fn<int> advance(int x) = x + STEP;
       }
   }

Inside a namespace, lookup starts in the innermost block's scope, then
continues through its enclosing namespaces and the file. A reopened block
can use the file's private members, such as ``STEP``, and add overloads.
Opening ``geometry::grid`` in its declaring file also makes ``STEP``
available there by its short name. If these blocks live in ``Geometry.co``,
another file can write
``using geometry::grid::Geometry: advance;`` and call
``geometry::grid::advance(3)``. Add ``using namespace geometry::grid;``
to call ``advance(3)`` directly. See the `namespace block example
<../../../Compiler/Tests/Frontend/Driver/Inputs/namespace-blocks/Geometry.co>`_
and `its caller <../../../Compiler/Tests/Frontend/Driver/Inputs/namespace-blocks/main.co>`_.

Importing a module
------------------

An ordinary dotted module path starts in the entry file's directory.
Files reached through ordinary project imports use that same root for
their imports. With ``src/main.co`` as the entry, ``math.math`` first looks
for ``src/math/math.co`` or ``src/math/math.clib``. With ``src/main/main.co``
as the entry, it first looks under ``src/main/math/``. The compiler then
checks the configured standard library if needed. A directory containing
both matching extensions makes the import ambiguous.

A whole-module import uses the last component as its qualifier.
``using math.math;`` lets the caller write ``math::program::add(1, 3)``.
Selecting a file-level declaration brings that name directly into scope.
For example, ``using math.math: program;`` binds the public namespace
itself, and ``using samples.Tools: LIMIT;`` binds the file-level constant
``LIMIT``. Use ``: *`` on a module to select all its public file-level
declarations. Two whole modules need distinct qualifiers in the same
file. Local bindings take precedence for provider and state-method access.
See the `qualified module example
<../../../Compiler/Tests/Frontend/Driver/Inputs/qualified-imports/main.co>`_.

Public imports
--------------

Use ``pub using`` to publish a selection among the importing file's exports.
For example, ``src/Arithmetic.co`` can contain this header.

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
`standard library guide <../../../Compiler/Stdlib/README.rst>`_.

Standard library prelude
~~~~~~~~~~~~~~~~~~~~~~~~

When the selected standard library provides ``std/prelude.co``, its public
declarations and the public names it brings into scope supply defaults to every
file. Local declarations and explicit imports take precedence. The shipped
prelude selects ``Number`` and ``Constrained`` from ``std::numeric`` and
``Range`` from ``std::range``. It opens ``std`` in the prelude itself, so
types such as ``Range<int>`` and bounds such as ``T: Number`` are available
throughout a program. See the `prelude source
<../../../Compiler/Stdlib/StandardLibrary/src/std/prelude.co>`_.
