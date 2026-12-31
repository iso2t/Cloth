.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

LLVM bindings and buffers
=========================

Lowering code calls the typed methods on `LoweredModule
<../../../Compiler/Backend/src/lowered_module.co>`_. The implementations
in ``src/module/`` share a `ModuleContext
<../../../Compiler/Backend/src/module/context.co>`_ that owns the LLVM
handles and records the first lowering failure. Check that each reference
belongs to this context before passing its handle to LLVM.

These methods can run in a separately compiled consumer. Keep functions
called across the native library boundary in the `Backend entry file
<../../../Compiler/Backend/src/api.co>`_. Only the provider compiles the
C bodies in ``src/llvm/``.

For example, ``LoweredModule.jump`` delegates to the `control flow code
<../../../Compiler/Backend/src/module/control_flow.co>`_. It checks the
destination block and calls ``buildJump`` in the entry file. That function
calls the `LLVM binding <../../../Compiler/Backend/src/llvm/control_flow.co>`_,
which uses `currentFunction <../../../Compiler/Backend/src/llvm/checks.h>`_
to check that the insertion block can still take a terminator. It returns
the block that emitted the branch so a later phi node can use the
correct predecessor.

LLVM reference buffers
----------------------

Each module context owns two reusable
`native buffers <../../../Compiler/Support/src/api.co>`_.
The `function ABI <../../../Compiler/Backend/src/function_abi.co>`_ uses
the `reference buffer bindings <../../../Compiler/Backend/src/llvm/core.co>`_
to pack LLVM references as arrays of host pointers, even when compiling
for a different target width. LLVM owns the types and values those
pointers refer to. The buffers own only the storage.

Check each reference against the module's context before filling the
array. Pass the address to one synchronous LLVM operation and finish
using it before reusing the buffer. An empty list always passes a null
pointer. `Dispatch tables <../../../Compiler/Backend/src/module/objects.co>`_
need methods and rows at once, and `indirect calls
<../../../Compiler/Backend/src/module/functions.co>`_ need arguments
and their types at once. Use the second buffer for the other array,
as in the `backend test
<../../../Compiler/Tests/Backend/Inputs/bootstrap_llvm.co>`_.

The `native helper <../../../Compiler/Support/include/cloth/native_buffer.h>`_
receives a stable handle and reserves space in bytes using the element
count and host element width. The allocation can move. Initialize every
element before reading it, including the words used to pack a floating
constant. If growth fails, the owner keeps the previous allocation.
Its destructor releases the largest allocation when the module leaves
scope. The `buffer test <../../../Compiler/Tests/Backend/native-buffer.test>`_
checks reuse, overflow and recovery after a failed resize.

Clang and C adapters
--------------------

The module's builder can also emit C adapter bodies and floating-point
helpers. Save the caller's insertion block before switching functions
and restore it before returning. Lowering appends at the end of a block.
The target layout and LLVM strings such as normalized target triples
have local owners that release them when setup finishes.

The `C interop pass <../../../Compiler/Backend/src/interoperability/c/compile.co>`_ owns
a separate pair of buffers for the duration of the pass. The first
holds Clang's argument pointers. Clear them before the input snapshot
expires. Between launches, the `C adapter
<../../../Compiler/Backend/src/llvm/c_binding.co>`_ uses that space for
the call arguments and then for each attribute list.

On Windows the second buffer holds the quoted command and its UTF-16
conversion. Once Clang exits, the `Clang driver
<../../../Compiler/Backend/src/interoperability/c/clang_driver.co>`_ reads the bitcode into
that buffer on every platform. LLVM borrows the bytes through a scoped
view. Destroy the view before reusing the buffer for another file.
Use the current byte count, excluding the trailing NUL, even if a
previous file required more space.

Native assembly
---------------

The `interop dispatcher <../../../Compiler/Backend/src/interoperability/dispatch.co>`_
visits local C and assembly sources for checking and emission. The
`assembly emitter <../../../Compiler/Backend/src/interoperability/assembly/emitter.co>`_
sends source-mapped blocks to Clang's assembler before publishing any
output. It appends file preambles and reachable standalone bodies to
LLVM module assembly. A private label identifies each standalone body.

For an assembly binding, Clang supplies a native declaration with the
target's C ABI attributes. The adapter consumes its temporary address
global and calls the symbol directly. The Cloth wrapper keeps the normal
linkage and handles Boolean conversion and byte snapshots.

The `operand lowering pass <../../../Compiler/Backend/src/interoperability/assembly/operands.co>`_
evaluates inputs in source order. LLVM receives early-clobber outputs,
then inputs and finally clobbers. Each read-write input references its
output index.
The `LLVM bridge <../../../Compiler/Backend/src/llvm/assembly.co>`_ always
marks inline assembly as having side effects. It keeps a memory clobber
for scheduling and can refine a read-only call's memory effects in IR.
The lowering pass extracts every result before starting checked stores.

`Backend <index.rst>`__
