.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Building an executable and a library
====================================

The `calculator example <../../examples/calculator>`_ includes two sibling
module directories in its ``build.k``. Each directory has a ``module.k``
beside its ``src/``. Project paths are relative to ``build.k``. A module's
API path is relative to its ``module.k``.

.. code-block:: text

   project "calculator" version="0.1.0" {
       include "Console"
       include "Arithmetic"

       target "executable" entry="Console/src/main.co"
       target "library" name="arithmetic-lib" module="Arithmetic"
   }

Declare the dependency
----------------------

The console calls functions from ``Arithmetic``. Put ``uses`` in
``Console/module.k``, beside the directory containing the caller.

.. code-block:: text

   module "Console" {
       uses "Arithmetic"
   }

Give ``Arithmetic/module.k`` the import name and public source file.

.. code-block:: text

   module "Arithmetic" api="src/api.co"

The `console entry <../../examples/calculator/Console/src/main.co>`_ imports
``add``, ``subtract``, ``multiply``, and ``divide`` from the
`Arithmetic API <../../examples/calculator/Arithmetic/src/api.co>`_.
Shuttle builds the modules reached through ``uses``. To use a module from
a project-owned entry such as ``src/main.co``, put ``uses`` inside that
``target`` node.

Build each target
-----------------

Shuttle looks for ``build.k`` in parent directories, so both targets are
available even from inside ``Console/src``. Start at the root of the Cloth
checkout.

.. code-block:: sh

   cd examples/calculator/Console/src
   shuttle build
   shuttle build arithmetic-lib

The first build produces the ``calculator`` executable. Run the path it
prints with ``6 '*' 7`` to get ``42``. The console accepts two signed
32-bit integers and one of ``+``, ``-``, ``*``, or ``/``. Division truncates
toward zero. The second build produces ``arithmetic-lib.o`` for other
Cloth projects to link.

The library target's name, ``arithmetic-lib``, selects the output.
The Cloth module name, ``Arithmetic``, is what another project writes in
its `dependency declaration <Dependencies.rst>`__.

`Shuttle manual <index.rst>`__
