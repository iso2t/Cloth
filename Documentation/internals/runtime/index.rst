.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Runtime and native support
==========================

The target runtime supplies the operations that emitted objects call
for storage, checked access, process services and diagnostics.
The compiler itself uses Support to manage temporary native storage.

* `Runtime components <Components.rst>`__ by operation and required C sources.
* `The C interface <Interface.rst>`__ for array layout, object ownership and text.
* `Native buffers <Buffers.rst>`__ in the compiler and its helper libraries.
* `Linking the target runtime <../../compiler/driver/Linking.rst>`__ into an executable.

`Compiler internals <../index.rst>`__
