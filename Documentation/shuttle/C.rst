.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

C sources and include directories
=================================

List C source files and include directories in the target or module that calls
C. Paths start at the ``build.k`` or ``module.k`` that declares them. For a
function named ``add_one``, save the following project as ``build.k``.

.. code-block:: text

   project "answer" {
       target "executable" entry="src/main.co" {
           native "c" {
               include-dir "vendor/include"
               source "vendor/add.c"
           }
       }
   }

Declare ``int add_one(int n);`` in ``vendor/include/add.h`` and define
``int add_one(int n) { return n + 1; }`` in ``vendor/add.c``. The include
directory lets the Cloth source use ``#include "add.h"``.

Place the `Cloth binding <../language/interop/Declarations.rst>`__ in
``src/main.co``. Run ``shuttle run`` from the project root. The program calls
``add_one(41)`` and exits with status 42. See the `Cloth binding example
<../compiler/driver/C.rst>`_ for the compiler commands.

Shuttle compiles each C source once for its target or module. A project
using a prebuilt library needs its Cloth API and object. Rebuilding the
library requires its C headers, sources and Clang.

For a compiled C library, declare a `static archive <Archives.rst>`__. To
generate a module directly from the header, use `bindings <Bindings.rst>`__.

`Shuttle manual <index.rst>`__
