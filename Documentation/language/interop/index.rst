.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Native interoperability
=======================

Use ``interop<C>`` to call C or ``interop<ASM>`` to write assembly for the
compilation target. The language names are case-sensitive. They have
special meaning only inside an interop header.

A file can have several C and assembly preambles. Put them after the
imports and before the first ordinary declaration. The compiler reads
each language's preambles in source order. C macros apply to C code only.

Calling native code
-------------------

* `C headers, named functions and C bodies <Declarations.rst>`__
* `Assembly symbols, function bodies and calling conventions <Assembly.rst>`__
* `Inline assembly and register bindings <Registers.rst>`__
* `Matching Cloth and C scalar types <CallingC.rst>`__
* `Passing a read-only byte buffer <Buffers.rst>`__
* `Bounds, lifetimes and native code responsibilities <Safety.rst>`__

Building a program
------------------

* `Compile and link C code <../../compiler/driver/C.rst>`__
* `Check, assemble and link native instructions <../../compiler/driver/Assembly.rst>`__

`Language reference <../index.rst>`__
