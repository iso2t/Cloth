.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Library calls and runtime services
==================================

The checked program tells lowering which primitive operation to emit, how to
pass its arguments and which formatter to call for printing, interpolation
or an explicit conversion.

A ``typeinfo`` value points to a module constant with the type's spelling,
element descriptor, rank, extent, width and predicates. `ModuleGlobals
<../../../Compiler/Backend/src/program/globals.co>`_ shares these constants,
enum field tables and boxed number descriptors across bodies. See `built-in
lowering <../../../Compiler/Backend/src/lowering/text/intrinsics.co>`_ and
`type metadata <../../../Compiler/Backend/src/lowering/type_metadata.co>`_.

Files and directories
---------------------

The `file runtime <../../../Compiler/Runtime/src/files.c>`_ borrows a
reusable buffer for each native path lookup. It copies the UTF-8 bytes
on POSIX and converts them to UTF-16 on Windows. Overlapping lookups
and paths larger than the buffer use separate storage. The runtime
releases the name as soon as the native call returns.

Each file stream or directory search belongs to its owner's object
registry slot. A file's slot also stores its read or write mode. Lowering
maps runtime status codes to the checked enum cases by name, so the
library can reorder its cases.

``File.readString`` reads into unpublished string storage. The remaining
size of a regular file gives an initial capacity hint capped at 8 MiB.
The reader respects the byte limit and probes for more input before
growing, including on pipes. It checks UTF-8 before publishing the
string and discards partial storage on a read or decoding failure.
The library reports those two errors separately.

For ``Path.entries()``, a private ``DirectorySearch`` owns the handle.
If reading a name fails, the runtime discards the partial array and
scope cleanup closes the search. After a successful read the library
checks the close result before moving the names to the caller. The
close operation clears the slot even on failure, so cleanup never
retries a close. See the `resource lifetime test
<../../../Compiler/Tests/Frontend/Driver/runtime-paths.co>`_ and the
`linked consumers <../../../Compiler/Tests/Frontend/Driver/stdlib-native.test>`_.

Numeric methods and output
--------------------------

A numeric method receives the primitive value at its declared width. The
checked receiver determines the signedness of integer operations and the
floating-point format in the specialized body. Numeric library intrinsics
lower to bit counting, radix conversion, floating-point absolute value,
floating-point formatting, and runtime error reporting.

Printing calls the selected formatter inside the imported Cloth console
function. ``println`` writes the newline separately so it can use the original
string. Its write intrinsic passes a string descriptor to
``cloth_rt_text_write_v2`` for standard output or
``cloth_rt_text_write_error_v2`` for standard error.

An integer division with a variable divisor needs a failure path for zero.
The runtime writes the diagnostic and terminates the process. The `runtime
dependencies <../runtime/Components.rst>`_ identify the C source a caller
needs when linking each operation.

Process termination
-------------------

For either ``std::exit`` overload, lowering embeds the caller's file name,
source line and byte span of the ``exit`` token in the object file. A constant
zero status needs no source excerpt. For a nonzero 32-bit status the process
runtime sends the excerpt to the same `Diagnostics renderer
<../../../Compiler/Diagnostics/src/cde/render.c>`_ used by the compiler.

For ``std::exit(code, reason)``, the caller evaluates both arguments in source
order. The intrinsic passes the converted 32-bit status, data pointer and
target-sized byte length to ``cloth_rt_exit_message``. A null reason supplies
a zero-length span. The `process runtime
<../../../Compiler/Runtime/src/process.c>`_ writes exactly that span,
including embedded zeros.

Neither helper returns. Both skip the cleanup instructions on normal return
paths. Registry shutdown releases storage without invoking user destructors.
The `linked exit tests
<../../../Compiler/Tests/Frontend/Driver/process-exit.test>`_ check argument
effects, output bytes and process status.

`Backend <index.rst>`__
