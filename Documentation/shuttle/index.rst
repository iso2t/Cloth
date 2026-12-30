.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Shuttle manual
==============

Shuttle creates, builds and runs Cloth projects. Start with
``shuttle init hello``, then run ``shuttle run hello``. The generated
``hello/build.k`` file describes the project in KDL v2.

To build one target and print its path, run ``shuttle build`` inside the
project. For a summary of commands and options, use ``shuttle --help`` or
``shuttle -h``.

Commands
--------

* `shuttle init <Init.rst>`__ — Start a project or add a module.
* `shuttle build <Build.rst>`__ — Select a target and choose the output directory.
* `shuttle run <Run.rst>`__ — Launch an executable and pass arguments.
* `Compiler and linker options <Toolchain.rst>`__ — Choose the tools, library and target width.

Project files
-------------

* `build.k and module.k <Manifest.rst>`__ — Names, paths, properties and defaults.
* `Modules and imports <Modules.rst>`__ — Provide a Cloth API for an executable.
* `Executable and library targets <Targets.rst>`__ — Build both from one project.
* `Dependencies <Dependencies.rst>`__ — Use another project from source or as a prebuilt library.

C integration
-------------

* `C sources and include directories <C.rst>`__
* `Generate a Cloth module from a C header <Bindings.rst>`__
* `Link a static C library <Archives.rst>`__

`Cloth documentation <../index.rst>`__
