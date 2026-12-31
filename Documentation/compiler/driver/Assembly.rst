.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Checking and emitting assembly
==============================

Use the ordinary driver commands for programs with `assembly functions
<../../language/interop/Assembly.rst>`__ or `inline instructions
<../../language/interop/Registers.rst>`__. Run ``cloth --print-target``
to check the architecture and ABI. An architecture selector in the
source requires a match.

Save the `two-argument example <../../language/interop/Assembly.rst#writing-a-function>`__
as ``add.co``. On x86-64 Linux these commands check it, produce three
output formats and link an executable that exits with status 42.

.. code-block:: sh

   build/cloth --src add.co
   build/cloth --kind executable --src add.co --emit llvm-ir -o build/add.ll
   build/cloth --kind executable --src add.co --emit assembly -o build/add.s
   build/cloth --kind executable --src add.co --emit object -o build/add.o
   cc build/add.o -o build/add
   build/add

The compiler uses Clang's integrated assembler for the selected target.
Use ``CLOTH_CLANG`` to select a Clang executable matching the compiler's
LLVM release. Checking includes unused bodies, even for ``--src`` alone
and ``--emit llvm-ir``. Assembly adds no runtime library. Other features
in the program can require the `Cloth runtime <Linking.rst>`__.

A named symbol supplied by another object must be present at link time.
For example, use ``cc build/main.o build/device.o -o build/main``.
When compiling a `library <Libraries.rst>`__, the provider owns its
preambles and native functions. Import the public Cloth API and link
the provider once.

Reading errors
--------------

* ``C1015`` marks an unterminated assembly block. Check balanced braces,
  quotes and the end of line comments.
* ``C2017`` identifies an unsupported language or use of it.
* ``C3162`` reports invalid assembly signatures, operands or control
  flow. Check the marked expression's width and the whole register
  family for conflicts.
* ``C3163`` reports an incompatible target or dialect.
* ``C4042`` reports an assembler failure. Look for the original source
  path, line and column in the assembler's diagnostic.

`Driver <index.rst>`__
