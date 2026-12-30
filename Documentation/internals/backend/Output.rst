.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Writing a verified module
=========================

The `output module <../../../Compiler/Backend/src/module/output.co>`_ verifies
the LLVM module before writing any output. For ``--emit llvm-ir``, the `output
bindings <../../../Compiler/Backend/src/llvm/output.co>`_ print the module as
text. For object and assembly output, they invoke the target machine.

The `driver <../../../Compiler/Frontend/src/driver.co>`_ checks that the
destination cannot overwrite an input source. The `writer
<../../../Compiler/Frontend/src/file/output_file.co>`_ borrows the bytes from
``OutputBuffer``, which owns the LLVM result independently of the module. The
driver can therefore release the lowering state and the module before writing
the file.

Replacing an existing file
--------------------------

The writer reserves a temporary filename in a native buffer and creates a
new file in the destination directory. If the name already exists, it tries
another. On Windows a second buffer holds the wide destination path until
the rename finishes.

The writer closes the new file before renaming it over the destination. A
failed check or write leaves the previous file intact. The `failure tests
<../../../Compiler/Tests/Frontend/Driver/emit-object-errors.test>`_ check both
the diagnostic and the contents of the existing file.

Checking the output
-------------------

The `driver test <../../../Compiler/Tests/Frontend/Driver/emit.test>`_ checks
filenames, assembles the output and runs the program. The `IR test
<../../../Compiler/Tests/Frontend/Driver/emit-llvm-ir.test>`_ assembles both
target widths with ``llvm-as`` and checks their triples. The `target tests
<../../../Compiler/Tests/Frontend/Driver/emit-object-targets.test>`_ inspect
the object format.

`Backend <index.rst>`__
