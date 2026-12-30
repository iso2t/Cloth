.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Import aliases
==============

An import alias changes the name you use for a module or a namespace in one
file. With ``using std::paths;``, you write ``std::Path``. With
``using fs = std::paths;``, you write ``fs::Path``.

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

The program prints ``routes/home``. The first import makes all public names in
``std::paths`` available through ``fs``. Writing ``: *`` has the same effect.
To limit the import to the two names used here, write
``using fs = std::paths: Path, pathOf;``.

Opening the alias with ``using namespace fs;`` would also make ``Path``
available without the prefix. In this file that would clash with the local
struct.

An alias replaces the whole qualifier. For example,
``using grid = geometry::grid::lib.Points: Point;`` gives you ``grid::Point``.
For a module's file-level declarations, ``using tools = samples.Tools: LIMIT;``
gives you ``tools::LIMIT``. Repeating an alias for the same path combines
the selections. Reusing it for a different path or a file-level declaration
reports ``C3104``.

You can combine aliased and ordinary imports. Each controls its own names,
and ``fs::Path``, ``std::Path`` and ``std::paths#Path`` all refer to the same
type when both imports are present. An alias never changes the file lookup
before ``#``.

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

The selection introduces only the new name. Renaming a type preserves its
identity. Renaming a function keeps all its public overloads and parameter
defaults.

You can combine the two kinds of alias. For example,
``using fs = std::paths: FilePath = Path;`` lets you write ``fs::FilePath``.
The original type is still available as ``std::paths#Path``. To import the
same declaration under two names, use separate imports. You cannot rename
``*``.

Opening selected names
----------------------

Select just the names you want to use without a qualifier. This example
keeps ``fs::Path`` qualified and makes ``pathOf`` available both ways.

.. code-block:: text

   using fs = std::paths;
   using namespace fs: pathOf;

   fn<fs::Path> defaultDirectory() = pathOf("routes");

Cloth resolves the file’s imports before it opens a namespace. The two
directives above can therefore appear in either order. If you restrict the
first import to ``Path``, the second line reports ``C3102`` because ``fs`` has
no visible ``pathOf``. Include ``pathOf`` in the first import to fix it.

Use ``using namespace fs: { FilePath = Path, pathOf };`` to give the
type a short name while keeping ``fs::Path``. If the import already
renamed ``Path`` to ``FilePath``, select ``FilePath`` in the opening.
Both ``using namespace fs;`` and ``using namespace fs: *;`` open every
visible member.

See `Imports <Imports.rst>`_ for selections and grouped imports.

`Names <index.rst>`__
