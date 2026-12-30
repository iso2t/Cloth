.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Namespaces
==========

A namespace groups declarations under one name. For example,
``std::println`` and ``std::sqrt`` both belong to ``std``, even though they
come from different files.

Each file imports the members it needs. Put ``using`` directives before the
first declaration. In ``using program::Tools: add;``, ``program`` names the
namespace, ``Tools`` identifies ``Tools.co`` and ``add`` names a public
function in that file. Call it as ``program::add(1, 3)``.

One namespace across files
--------------------------

Suppose a project defines three arithmetic functions. Two are in
``src/math/math.co`` and one is in ``src/foo/bar.co``. Both files declare
``namespace program`` and mark the functions ``pub`` so other files can use
them.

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

The entry file only needs ``add`` and ``subtract`` for now, so it selects
those two functions.

.. code-block:: text

   // src/main.co
   using program::math.math: add;
   using program::foo.bar: subtract;
   using std::console;

   pub fn main() {
       std::println(program::add(1, 3));
       std::println(program::subtract(5, 2));
   }

The program prints 4 and then 3. Dots in ``math.math`` stand for directory
separators, so the first import looks in ``math/math.co``. It selects every
public overload of ``add`` in the ``program`` namespace there. The second
import lets ``main`` use the same ``program::`` prefix for ``subtract``.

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

The call ``advance(3)`` returns 5. The second block can read ``STEP``
because it reopens the same namespace in the same file. A reopened block can
also add overloads. Cloth looks up a name in the innermost namespace first,
then in its enclosing namespaces and finally at file scope.

In this file, ``using namespace geometry::grid;`` makes even the private
constant ``STEP`` available by its short name. In another file you can import
only public names. If the definitions above are in ``Geometry.co``, write
``using geometry::grid::Geometry: advance;`` and call
``geometry::grid::advance(3)``. Add ``using namespace geometry::grid;`` to
call ``advance(3)`` directly.

`Names <index.rst>`__
