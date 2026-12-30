.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Building the LLVM backend
=========================

The `Backend library <../../Compiler/Backend/src/api.co>`_ uses the LLVM C API. To build
just the library and its dependencies, run the following command from
the repository root.

.. code-block:: sh

   export C_INCLUDE_PATH="$(llvm-config --includedir)${C_INCLUDE_PATH:+:$C_INCLUDE_PATH}"
   build/shuttle/debug/shuttle build backend --manifest-path Compiler

Shuttle prints the path to ``backend.o``. The `Frontend API
<../../Compiler/Frontend/src/api.co>`_ exposes the checked program and
syntax types to the backend. The driver owns the program and keeps its
source units alive until lowering finishes.

The `backend test <../../Compiler/Tests/Backend/bootstrap-llvm.test>`_ shows
how to compile a separate client and link the backend with Diagnostics,
Support, the Cloth runtime and LLVM. Without `toolchain.c
<../../Compiler/Bootstrap/toolchain.c>`_, a standalone client that calls
``targetTriple`` gets LLVM's default target.

Creating and releasing a module
-------------------------------

Create a `LoweredModule <../../Compiler/Backend/src/lowered_module.co>`_ with
the triple from ``cloth --print-target`` and the pointer width used for
checking. Check ``valid()`` before lowering. The module checks LLVM's data
layout and verifies the IR before writing LLVM IR, assembly or an object file.

An `output buffer <../../Compiler/Backend/src/module/output.co>`_ owns its
bytes and can outlive the module. Type, function and value references are
valid only while their module lives. When the owner leaves scope, its `module
context <../../Compiler/Backend/src/module/context.co>`_ releases the LLVM
module, context, target machine, builder and `scratch buffers
<../internals/backend/Module.rst#llvm-reference-buffers>`_. An early return
after failed initialization needs no extra cleanup.

The `example consumer <../../Compiler/Tests/Backend/Inputs/bootstrap_llvm.co>`_
declares both functions before building their bodies. It uses scalar
parameters, local slots, integer constants, addition, calls and returns
to build the equivalent of `a small Cloth program
<../../Compiler/Tests/Backend/Inputs/bootstrap_add.co>`_. It constructs the functions
directly to exercise the `LLVM bindings
<../internals/backend/Module.rst>`_ in isolation.

`Contributing to Cloth <index.rst>`__
