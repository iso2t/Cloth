.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Lifetime and bounds checks
==========================

Check a dynamic array index at its full signed or unsigned width before
converting it to a pointer-sized offset. Otherwise a wide, out-of-range
value could become a valid index after truncation. Even extracting a
constant fixed-array cell requires a bounds guard. Array element addresses
use LLVM ``getelementptr`` without the ``inbounds`` promise.

If a later argument or the right-hand side of an assignment can change a
growable buffer, check the saved coordinate again against its current
length. Traversal takes a snapshot of a mutable array before the body can
clear it. Equality can use a known fixed cell count only for inline storage.

Eliminating redundant checks
----------------------------

When the frontend proves a receiver is live, lowering can omit the check
until an operation could destroy the instance. A call rechecks its receiver
after arguments that could do so. Direct access to ``self`` in a destructor
uses the still-registered identity.

A borrowed address can skip the owner check only when the owner is absent or
a constant zero. It still checks any array generation. An independent
immutable local can avoid a snapshot because evaluating an index cannot
rebind it.

The `optimization guard test
<../../../Compiler/Tests/Frontend/Driver/optimization-guards.test>`_ compiles
the same generated IR at LLVM O0 and O3 and compares both results and runtime
diagnostics.

C argument attributes
---------------------

For byte-sized C parameters and results, the `runtime bindings
<../../../Compiler/Backend/src/llvm/runtime.co>`_ add LLVM ``zeroext``
attributes to both the declaration and the call where the target C ABI
requires them. An optimized C runtime can read the full argument register
and rely on those upper bits being zero. The `sanitizer test
<../../../Compiler/Tests/Frontend/Driver/sanitizer-model.test>`_
checks these attributes in generated IR and runs with ASan and UBSan.

`Backend <index.rst>`__
