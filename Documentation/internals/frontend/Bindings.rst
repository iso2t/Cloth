.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Bindings and assignment
=======================

In ``int width, height = 640, 480;``, both names get their type from the same
``int``. The `binding checker
<../../../Compiler/Frontend/src/semantic/statements/bindings.co>`_ builds a
`BindingPlan
<../../../Compiler/Frontend/src/semantic/statements/bindings/annotations.co>`_
that pairs each target's type hint with the annotation that supplied it. An
empty hint requests independent inference. The `eager binding checker
<../../../Compiler/Frontend/src/semantic/statements/bindings/eager.co>`_ and
the assignment checker share the check on the number of results.

For a reference, the checker `captures the storage path
<../../../Compiler/Frontend/src/semantic/statements/bindings/storage.co>`_
before the new name can shadow its source. A `deferred block
<../../../Compiler/Frontend/src/semantic/statements/bindings/deferred.co>`_
uses the declared types as its return signature and saves its writes for
later reads.

Grouped destinations
--------------------

An ``Assignment`` stores its targets before the source, while every child
of an ``Update`` is a target. The `update checker
<../../../Compiler/Frontend/src/semantic/statements/updates.co>`_ records the storage
type, operand type, operator body and operand projection per target and
specialization. This keeps operator selection separate from any call
used to obtain a destination or produce several results.

Use ``Node.targetCount()`` to locate the source of an assignment.
One source child can represent a scalar broadcast, a ``ResultList``
or a call with multiple results. Only a result list has a separate
syntax node for each operand. Preserve the type annotation's source
span when expanding a group so an inherited type error can identify
both the annotation and the failing initializer.

For plain multiple assignment, inspect declarations for contextual
types before checking the producer. Resolve each writable place in
store order, so an earlier store can establish presence for a later
index. An indexed setter uses its corresponding result type during
overload selection.

Conditional and constrained updates
-----------------------------------

For an update of a constrained local, save its known value before
checking the operands. A later operand can change a local read by an
earlier one. Use a constant proof only when it describes the value at
the point of evaluation. Otherwise leave the range check to the store.
See the `update cases
<../../../Compiler/Tests/Frontend/Semantic/grouped-updates-cases.test>`_.

The `conditional assignment checker
<../../../Compiler/Frontend/src/semantic/statements/conditional_updates.co>`_
uses the declared storage type even when a read would see only the payload.
For each operand that can be skipped, the checker compares the effects of
evaluating it with those of skipping it. It tracks the original nullable slots
through intervening writes and merges possible borrow targets.

The `lifetime pass
<../../../Compiler/Frontend/src/semantic/ownership/move_lifetime.co>`_ visits
a shared operand once and accounts for moves on any path, including paths that
skip the operand. See the `conditional assignment cases
<../../../Compiler/Tests/Frontend/Semantic/conditional-updates-cases.test>`_.

`Frontend <index.rst>`__
