.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

How To Build
============

To build the compiler written in Cloth from a published seed, follow the
`release installation and bootstrap instructions
<../../Bootstrap/README.rst#install-the-first-seed>`_. The default Make
target below builds the C++ reference compiler.

The native compiler uses GNU Make, a C++ compiler that accepts ``-std=c++26``,
a C compiler for its bundled libraries, and the LLVM development headers and
libraries with native target support. Make queries ``llvm-config`` from
``PATH``. Set ``LLVM_CONFIG`` to select another installation.

On Ubuntu 24.04, install GCC 14 and LLVM 18 and select them before running Make.

.. code-block:: console

   sudo apt install g++-14 llvm-18-dev
   export CC=gcc-14 CXX=g++-14 LLVM_CONFIG=llvm-config-18

Use a separate ``BUILD_DIR`` for each LLVM installation when switching
between them.

On Windows, the MSYS2 UCRT64 package ``mingw-w64-ucrt-x86_64-llvm``
supplies the development files. MinGW also supports an MSVC-built LLVM
SDK with ``LLVM-C.lib``. Keep the selected LLVM installation's binary
directory on ``PATH`` so Windows can load its DLL.

Run these commands from the Cloth repository root.

On Linux and macOS, use GNU Make.

.. code-block:: console

   make
   make run

On Windows, use MinGW Make.

.. code-block:: console

   mingw32-make
   mingw32-make run

The default target builds ``build/cloth`` or ``build/cloth.exe``, copies the
standard library sources to ``build/lib/cloth/stdlib``, and packages the
native runtime under ``build/lib/cloth/<target>``, where ``<target>`` is the
LLVM triple reported by ``cloth --print-target``. When the C toolchain uses
another spelling, Make also keeps the archive under that directory name.
For example, a 64-bit MinGW build supplies both ``x86_64-w64-windows-gnu``
and ``x86_64-w64-mingw32``. Keep the compiler and
its ``lib/`` directory together when moving a build. Use ``make stdlib`` to
refresh the bundled sources or ``make runtime`` to build the runtime archive.
See the `Shuttle project guide <../../Shuttle/README.rst>`_
for building Shuttle with Cargo and selecting a second target width. The
``run`` target is a frontend smoke check. It checks ``Stdlib/StandardLibrary/src/Library.co``
and its imports in library mode, using ``Stdlib/StandardLibrary/src`` as the standard library
root. Success is silent apart from Make's command output.

With the compiler built, `write and run your first Cloth program
<../getting-started/FirstProgram.rst>`_.

The `Stdlib guide <../../Stdlib/README.rst#validate-the-library-sources>`_
also gives the command for checking every shipped module at each supported
target width. The `testing guide <../contributing/Testing.rst>`_ lists the
tools required by the test suite.

Use angle brackets for project headers, such as
``#include <lexer/lexer.hpp>``. Make and clangd both read
``compile_flags.txt`` for the C++ standard and include paths. Use ``CC``,
``CXX`` and ``BUILD_DIR`` to select compilers and an output directory.
