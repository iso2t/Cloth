.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Creating a project
==================

Run ``shuttle init [PATH]`` to create a project. If the tools are not
installed, see `building Cloth <../contributing/Building.rst>`__.
From the Cloth checkout, ``make`` builds ``build/cloth`` and
``build/shuttle/debug/shuttle`` by default. Put both directories on
your ``PATH`` or pass the compiler path with ``--compiler``.

.. code-block:: sh

   shuttle init hello
   cd hello
   shuttle run

The new program prints ``Hello, world!``. Shuttle takes the project name from
the directory name and creates ``src/main.co`` and ``build.k``. If either
already exists, initialization stops and preserves the existing files.

To initialize the current directory, use ``shuttle init`` with no path. For
the ``hello`` project, the generated ``build.k`` looks like this.

.. code-block:: text

   project "hello" version="0.1.0" {
       target "executable" entry="src/main.co"
   }

To add a module to an existing project, run ``shuttle init --module NAME``
inside it. See `modules and imports <Modules.rst>`__ for the changes to
the manifest and source files. To build a standalone library instead,
see `target declarations <Manifest.rst#targets>`__.

`Shuttle manual <index.rst>`__
