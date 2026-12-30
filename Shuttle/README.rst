.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Building Cloth projects with Shuttle
====================================

Shuttle creates, builds and runs Cloth projects. From the checkout root, run
``cargo build --release --locked --manifest-path Shuttle/Cargo.toml`` to
build Shuttle. Add its output directory and the directory containing
``cloth`` to your ``PATH``.

* `Shuttle manual <../Documentation/shuttle/index.rst>`__
* `Project and module manifests <../Documentation/shuttle/Manifest.rst>`__
* `Build a target <../Documentation/shuttle/Build.rst>`__

A first executable
------------------

Run ``shuttle init hello`` to `create the manifest and entry point
<../Documentation/shuttle/Init.rst>`__.

Run a project
-------------

Run ``shuttle run hello``. Put `arguments for the program <../Documentation/shuttle/Run.rst>`__
after ``--``.

Add a module to a project
-------------------------

Inside a project, ``shuttle init --module Math`` creates a
`module declaration and source directory <../Documentation/shuttle/Modules.rst>`__.

Build an executable and a library
---------------------------------

See how the `calculator project <../Documentation/shuttle/Targets.rst>`__ shares
arithmetic between a program and a library.

C sources and headers
---------------------

`List the source files and header directories <../Documentation/shuttle/C.rst>`__
in the manifest of the target that uses them.

Import a C header as a Cloth module
-----------------------------------

`Select declarations from a header <../Documentation/shuttle/Bindings.rst>`__
and give the generated functions Cloth names.

Link a static C library
-----------------------

Use an `archive entry <../Documentation/shuttle/Archives.rst>`__ to link a vendor
library without rebuilding it.

Use a library from another project
----------------------------------

Declare a `dependency <../Documentation/shuttle/Dependencies.rst>`__ and choose
whether to build it from source or use an existing object.

Check the shipped standard library
----------------------------------

`Build the library project <../Documentation/shuttle/Toolchain.rst#checking-the-shipped-standard-library>`__
to check the imports in ``Library.co``.

Target and tool selection
-------------------------

`Override the compiler, linker and library paths <../Documentation/shuttle/Toolchain.rst>`__
or select the target width.
