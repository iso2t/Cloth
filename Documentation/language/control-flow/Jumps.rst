.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Break, continue and return
==========================

``break`` exits the innermost loop whose body contains the jump.
Execution resumes after that loop, skipping any remaining step or
condition check. ``continue`` skips the rest of the current iteration.
In both ``while`` and ``do`` loops it goes straight to the condition.
A range loop runs its step. An array or collection loop advances to the
next captured element.

Both jumps require an enclosing loop body. A jump inside a loop guard
targets the guarded loop. A jump in a nested loop's condition or
iteration source targets the surrounding loop. For example,
a ``break`` in the trailing condition of an inner ``do`` loop exits the
outer loop. See the examples of `jumps in loop conditions
<../../../Compiler/Tests/Frontend/Driver/Inputs/loop-jumps.co>`_ and `jumps in array
iteration sources <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-iteration-values.co>`_.

Scalar operators evaluate their operands in source order. If an operand
executes ``break``, ``continue``, ``return``, or a call to ``std::exit``,
earlier side effects are preserved. Execution skips the remaining operands
and the enclosing operation.

Return
------

A ``return`` statement leaves the current function or method.
A bare ``return;`` leaves one that has no results. Supply the declared
`return values <../functions/ReturnValues.rst>`_ in order when the
function has results.

A `jump guard <../guards/Jumps.rst>`_ can skip any of these jumps.
Leaving a scope releases the `local owners
<../ownership/Owners.rst#local-owners>`_ in that scope.

`Control flow <index.rst>`__
