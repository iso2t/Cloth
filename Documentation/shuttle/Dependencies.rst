.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Libraries from another project
==============================

Suppose you want to call ``add`` from the `calculator project
<Targets.rst>`__. Create a project named ``consumer`` beside ``calculator``.
In ``consumer/build.k``, tell Shuttle where to find ``Arithmetic`` and which
target uses it.

.. code-block:: text

   project "consumer" {
       dependency "Arithmetic" path="../calculator"
       target "executable" entry="src/main.co" {
           uses "Arithmetic"
       }
   }

Save this program as ``consumer/src/main.co``. Running ``shuttle run`` from
``consumer`` builds the library and the executable. The program exits with
status 42.

.. code-block:: text

   using Arithmetic: add;
   pub fn<int> main() = add(40, 2) -> int;

Source and prebuilt libraries
-----------------------------

The dependency path can point to the project directory or its ``build.k``.
Shuttle finds the library target by the Cloth module name, ``Arithmetic``. By
default it compiles each library once per executable build.

To reuse an existing object, first run ``shuttle build arithmetic-lib`` inside
``calculator`` for the same target width. Then add ``prebuilt=#true`` to the
``dependency`` line in ``consumer/build.k``. Keep the library's manifest, API
source and imports available for type checking and generic specialization.
Check `runtime compatibility
<../compiler/driver/Linking.rst#runtime-compatibility>`_ before reusing
objects from an older compiler.

When to rebuild a provider
--------------------------

Before linking, Shuttle compares the interface recorded in the object with
the library source it checked for this executable. Even a change that leaves
the parameter types alone can require a rebuild.

Swapping two ``int`` parameter names changes which values a named call passes.
Swapping two ``int`` fields changes their offsets in a returned struct. A
function returning a borrowed pointer also records which parameter supplied
it. Returning a different parameter changes that record, even if both have the
same type.

When Shuttle can identify a changed function, the diagnostic names it.
If the interfaces differ or an older object lacks a record, rebuild the
library target named in the diagnostic for the same target width. See
`Native libraries <../compiler/driver/Libraries.rst>`_.

`Shuttle manual <index.rst>`__
