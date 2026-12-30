.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Assignments and grouped writes
==============================

In a `grouped update
<../../../Compiler/Backend/src/lowering/updates/grouped.co>`_, a later operand
can replace the buffer containing an earlier destination. Capture each
destination before loading the old values. Preserve the array indices and
borrow descriptors while evaluating the operands. Evaluate a shared producer
once, then select its results before computing replacements.

Before storing, refresh growable array addresses and validate overloaded
indices again. Check the enclosing invariants after each uninterrupted
sequence of direct stores and before invoking a setter or mutating operator.
The `grouped destination tests
<../../../Compiler/Tests/Frontend/Driver/grouped-destinations.co>`_ cover
index effects, a replaced array buffer and two fields of a guarded struct.

For a dedicated struct operator on an array cell, the captured
coordinates identify the receiver. As ``refresh`` walks the current
buffers, ``ReceiverBorrow`` links each generation to its parent.
Pass the resulting borrow to the operator so its body still detects
invalidation. An explicit reference keeps its original generation.
See `struct receivers <../../../Compiler/Backend/src/lowering/structs/receiver.co>`_
and `rectangular rows <../../../Compiler/Backend/src/lowering/arrays/rectangular.co>`_.

Conditional updates
-------------------

For `conditional updates
<../../../Compiler/Backend/src/lowering/updates/conditional.co>`_, save the
truth or presence test for every destination before lowering any operand.
Branch on the union of the tests for a shared producer. Branch separately
for each pairwise operand, conversion and store. A skipped setter keeps
the pending invariant checks for surrounding direct writes. The
`ownership tests <../../../Compiler/Tests/Frontend/Driver/conditional-ownership.co>`_
exercise unused class results and independent array snapshots.

When several results contain class handles and at least one is an
aggregate, `resultOwners <../../../Compiler/Backend/src/lowering/ownership/results.co>`_
reserves the temporary owners by result position.
On the edge that performs a store, select only that position's owners.
Cleanup releases any unselected results. The `grouped ownership test
<../../../Compiler/Tests/Frontend/Driver/grouped-ownership.co>`_ checks
destructor order for an unused result and an early return.

Receiving several values
------------------------

For plain multiple assignment, `receive
<../../../Compiler/Backend/src/lowering/assignments/distribution.co>`_ evaluates the
producer once. It uses `selectResult
<../../../Compiler/Backend/src/lowering/results.co>`_ to extract each
value and saves them all before the first write. During writeback it
selects one destination at a time, including the receiver and key of a
custom index setter. This lets later indices observe earlier stores.

When one floating-point literal supplies several destinations of different
precision, `distributedValue <../../../Compiler/Backend/src/lowering/results.co>`_
uses `floatLiteral <../../../Compiler/Backend/src/lowering/expressions/literals.co>`_
to round the original text directly at each precision. In the `grouped
declaration test <../../../Compiler/Tests/Frontend/Driver/declaration-groups.co>`_,
``1.00000001`` rounds to ``1.0`` for ``float<16>`` and stays above ``1.0`` for
``float<64>``.

`Backend <index.rst>`__
