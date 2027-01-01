.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Expressions and branches
========================

An argument can return from the caller before the callee starts. Preserve
the effects of arguments already evaluated, then skip the remaining operands
and the call itself.

Use the selected call and parameter bindings to evaluate explicit arguments
in written order. At a branch join, give an LLVM ``phi`` node an incoming
value only from a block that reaches the join. See `expression dispatch
<../../../Compiler/Backend/src/lowering/expressions.co>`_ and `control-flow
lowering <../../../Compiler/Backend/src/lowering/control_flow.co>`_.

For a `cast or type check
<../../../Compiler/Backend/src/lowering/expressions/unary.co>`_, a selected
operator takes precedence over a state operation. A `provider
<../../../Compiler/Backend/src/lowering/expressions/names.co>`_ such as
``::type`` evaluates a value receiver for its effects even when the result
depends only on the receiver's type. The `metadata tests
<../../../Compiler/Tests/Frontend/Driver/type-metadata-constants.co>`_ count
calls to ``sample`` in ``sample(calls)::type::extent``.

For `built-in scalar operations
<../../../Compiler/Backend/src/lowering/expressions/binary.co>`_, arithmetic
converts the left operand before evaluating the right. Comparisons evaluate
both operands before converting either one.

Matching a subject
------------------

For a match, save the subject once before entering the conditional branches.
For a named subject, use the same immutable binding for explicit reads and
implicit comparisons. A direct jump uses the enclosing return or loop
target. Only arms that reach the join supply results.

A payload test branches on the presence flag before evaluating its right
operand. The absent edge can still reach later arms even if the operand
returns from the function. Restore the outer subject after lowering a nested
match. Exhaustiveness lets the final failed test end in ``unreachable`` when
there is no fallback. See the `match result tests
<../../../Compiler/Tests/Frontend/Driver/match-results.co>`_ and `named match
tests <../../../Compiler/Tests/Frontend/Driver/named-matches.co>`_.

Conditional effects
-------------------

Lower ``LoopGuard`` as a conditional statement inside ``loopBody``, after
installing the loop's jump targets. A failed test skips the body and
reaches the same cleanup and continuation as ``continue``. This keeps
the range step, snapshot advance, or ``while`` test reachable even when
every path through the body jumps. The `loop guard tests
<../../../Compiler/Tests/Frontend/Driver/loop-guards.co>`_ include a
rejected iteration whose step triggers the range progress check.

For ``JumpGuard``, the true branch lowers the original jump, including
return value evaluation and any cleanup needed to leave the scope. The
false branch continues in the current scope. The `jump guard tests
<../../../Compiler/Tests/Frontend/Driver/jump-guards.co>`_ check evaluation
order for multiple results and ownership when a guarded move is skipped.

Lower ``StateGuard`` as a conditional statement. Keep the receiver,
payload or arguments, and transition or dispatch in the true branch.
The false branch reaches the next statement without entering the state
runtime. The `state guard tests <../../../Compiler/Tests/Frontend/Driver/state-guards.co>`_
trace receiver and argument evaluation, entry hooks and dispatch.

For ``AssignmentGuard``, branch on the condition before computing a
destination. On the true branch, the `assignment dispatcher
<../../../Compiler/Backend/src/lowering/assignments.co>`_ lowers the original
assignment or update. The false branch skips index validation, value
evaluation and binding checks. The `assignment guard tests
<../../../Compiler/Tests/Frontend/Driver/assignment-guards.co>`_ trace
an overloaded indexed update and both values of a swap.

Guarded member access
---------------------

`Guarded access
<../../../Compiler/Backend/src/lowering/nullable/guarded_access.co>`_
evaluates the receiver once. When the checked type is nullable, its
presence byte branches around the continuation. Only the present branch
evaluates the member, indices and arguments. A frontend presence proof
supplies the payload directly.

The first call along the field and index chain determines what the
``GuardValue`` variant captures. In ``list?.items.removeAt(i).value``,
the removal needs the original array even though the expression ends
with a field read.

* ``Value`` supplies a field read, a temporary, or the receiver of a
  primitive or class method such as ``values?.numbers[i].smaller(50)``.
* ``Projected`` keeps the destination path for an array mutation. If
  evaluating ``i`` moves the parent array, lowering follows the saved
  coordinates to find the field again.
* ``Borrowed`` keeps the address, owner and permission for a struct
  method such as ``bag?.child?.add(x)`` or ``bag?.cells[i].add(x)``.
  The call checks that the stored receiver is still valid after
  evaluating the arguments.

The `guarded mutation tests
<../../../Compiler/Tests/Frontend/Driver/guarded-array-mutations.test>`_
check the array after a removal. The `guarded receiver tests
<../../../Compiler/Tests/Frontend/Driver/guarded-receivers.co>`_ check
stored fields, skipped arguments and invalidated owners.

A plain field result becomes present, and an already nullable field keeps its
own tag. The absent edge supplies a null result to the join. The `guarded
field test
<../../../Compiler/Tests/Frontend/Driver/guarded-struct-field.test>`_ covers
nested guards, fallback side effects, and a receiver that returns early.

`Backend <index.rst>`__
