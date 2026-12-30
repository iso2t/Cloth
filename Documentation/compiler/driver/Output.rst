.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Object files, assembly and LLVM IR
==================================

Compile the source file that defines ``main``. The emitted module
contains the entry point and the functions it calls. Link an
object with a C compiler for the same platform and width to produce an
executable. Shuttle handles these steps in `Run your first Cloth program
<../../guide/FirstProgram.rst>`_.

For the commands below, use the `two-file example <Linking.rst>`__
for ``build/main.co`` and run from the checkout root.

Assembly
--------

Use ``--emit object`` to write an object beside the source. To inspect
assembly, use ``--emit assembly``. These commands write a listing to an
explicit path and assemble it for the native target with LLVM's assembler.

.. code-block:: sh

   ./build/cloth --kind executable --src build/main.co --emit assembly -o build/listing.s
   llvm-mc --filetype=obj build/listing.s -o build/listing.o

LLVM IR
-------

Use ``--emit llvm-ir`` to inspect the verified LLVM instructions before
machine code generation. The module's ``target triple`` matches
``--print-target`` for the selected width. These commands write the IR
for the console example and assemble it to LLVM bitcode.

.. code-block:: sh

   ./build/cloth --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/println.co --emit llvm-ir -o build/println.ll
   llvm-as build/println.ll -o build/println.bc

Destination and target
----------------------

The destination directory must already exist. A successful write
replaces an existing regular file. If compilation fails, the old file
keeps its contents. Cloth rejects paths that would overwrite the entry
source or any of its imports.

On x86, ``--target-bits 32`` selects i386 and ``--target-bits 64``
selects x86-64. The toolchain used to build Cloth determines the object
format. Linux uses ELF and Windows uses COFF. The default width is the
native pointer width. The choice also affects `integer size and alignment
<../storage/Integers.rst>`_.

See `output options <../Flags.rst#native-output>`__ for default paths
and file extensions. Use `--print-target <../Flags.rst#target-width>`__
to check the target triple before linking.

`Driver <index.rst>`__
