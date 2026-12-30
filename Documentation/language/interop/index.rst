.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Calling C from Cloth
====================

A top-level Cloth function can name a C symbol or contain a small C
body. The Cloth declaration controls how callers pass arguments and
receive a result. The C declaration controls the native calling convention.

Binding a function
------------------

* `Header preambles, named functions and C bodies <Declarations.rst>`__
* `Matching Cloth and C scalar types <CallingC.rst>`__
* `Passing a read-only byte buffer <Buffers.rst>`__
* `Bounds, lifetimes and native code responsibilities <Safety.rst>`__
* `Compiling and linking a binding <../../compiler/driver/C.rst>`__

`Language reference <../index.rst>`__
