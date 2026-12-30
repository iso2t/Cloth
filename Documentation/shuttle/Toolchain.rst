.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Target and tool selection
=========================

Shuttle asks ``cloth --print-target`` for the target triple. It looks for
``lib/cloth/<target>/libcloth_runtime.a`` beside the compiler. If the archive
is missing, Shuttle reports the requested triple and the path it searched.
On x86, select a width with ``--target-bits 32`` or ``--target-bits 64``.

Tool overrides
--------------

Build options take precedence over the corresponding environment variables.

.. list-table::
   :header-rows: 1

   * - Option
     - Environment
     - Value
   * - ``--compiler``
     - ``CLOTHC``
     - Overrides the project's bootstrap seed. Projects without a seed default to ``cloth`` on ``PATH`` or beside Shuttle.
   * - ``--cc``
     - ``CC``
     - GCC-compatible C linker driver for the target. Defaults to ``gcc`` on Windows and ``cc`` elsewhere.
   * - ``--runtime-dir``
     - ``CLOTH_RUNTIME_DIR``
     - Directory containing the per-triple runtime directories.
   * - ``--stdlib``
     - ``CLOTH_STDLIB``
     - Override the standard library bundled with the selected compiler.

Building a 32-bit runtime
-------------------------

Run ``make runtime RUNTIME_TARGET_BITS=32`` from the Cloth checkout.
On Windows use ``mingw32-make``. Set ``RUNTIME_CC`` and ``RUNTIME_AR`` to
choose the compiler and archiver. The C toolchain must supply libraries
for that width.

On i686 Linux, conversions between floats and integers wider than 64 bits
can require 128-bit compiler builtins that the system ``libgcc`` omits.
Use a linker driver with those builtins or a ``--cc`` wrapper that links
a matching compiler runtime.

Bootstrap compiler
------------------

A compiler project can declare one ``bootstrap-seed`` in its root
``build.k``, as in the `compiler manifest <../../Compiler/build.k>`_.
Both ``build`` and ``run`` execute that file as the compiler for the entire
build. The path is relative to the manifest and must resolve inside
the project. A dependency's seed has no effect. Use a trusted seed and
keep it separate from the target outputs. If the seed is missing,
`install it <../contributing/Bootstrap.rst>`_ or pass
``--compiler PATH`` to select another compiler.

Checking the shipped standard library
-------------------------------------

The `standard library project <../../Compiler/Stdlib/build.k>`__ checks
the components imported by `Library.co <../../Compiler/Stdlib/StandardLibrary/src/Library.co>`__.
It produces ``Cloth-Standard-Library.o`` with no public exports.
Run the command from the repository root.

.. code-block:: sh

   cargo run --locked --manifest-path Shuttle/Cargo.toml -- build --manifest-path Compiler/Stdlib/build.k --compiler build/cloth --stdlib Compiler/Stdlib/StandardLibrary/src

Applications can write ``using std::console;`` and call ``std::println("ready")``,
or select individual names with imports such as ``using std::console: println;``.
Shuttle links each executable
with the selected target's ``libcloth_runtime.a``, which supplies native
helpers such as the console writer. See the
`console example <../../Compiler/Tests/Frontend/Driver/Inputs/println.co>`_.

`Shuttle manual <index.rst>`__
