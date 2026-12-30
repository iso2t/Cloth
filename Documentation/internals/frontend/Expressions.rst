.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Expressions and operators
=========================

Use ``expression`` when a call can produce several results, and ``scalar``
when the context requires one value. Both entry points in the `expression
checker <../../../Compiler/Frontend/src/semantic/expressions/expressions.co>`_
use the same `dispatcher
<../../../Compiler/Frontend/src/semantic/expressions/checking.co>`_ to select
a check by node kind. If narrowing changes the type visible at a read,
``expression`` records both the narrowed type and the original storage type.

For an unqualified name, `name lookup
<../../../Compiler/Frontend/src/semantic/expressions/names.co>`_ checks
``self`` and local bindings first. In a parameter default, the
`local binding checker
<../../../Compiler/Frontend/src/semantic/expressions/locals.co>`_
allows references to earlier parameters. The current parameter and
later parameters still hide outer declarations with the same name.
See the `parameter default cases
<../../../Compiler/Tests/Frontend/Semantic/value-semantics-cases.test>`_.

Array literals
--------------

The `array literal checker
<../../../Compiler/Frontend/src/semantic/expressions/arrays.co>`_
looks for an element type before evaluating the elements in source
order. In ``[[1], [2, n]]`` with ``n`` of type ``int<64>``, the second
row supplies the type ``int<64>[2]``. The checker reports the length
mismatch at ``[1]``. See the `array diagnostics
<../../../Compiler/Tests/Frontend/Semantic/diagnostic-output.test>`_.
For a `struct literal
<../../../Compiler/Frontend/src/semantic/expressions/literals.co>`_,
each field's declared type supplies the hint for that position.
See the `array of structs tests
<../../../Compiler/Tests/Frontend/Driver/array-of-structs.test>`_.

Checking binary operators
-------------------------

The `binary checker <../../../Compiler/Frontend/src/semantic/operators/binary.co>`_
keeps the operator and both operand IDs in a `BinarySite
<../../../Compiler/Frontend/src/semantic/operators/operands.co>`_. It can
infer a `type hint <../../../Compiler/Frontend/src/semantic/operators/hints.co>`_
from the other operand's declaration before checking that operand.
For example, in ``2 is saved``, a local ``Range<int>`` supplies the type
of ``2``. If the literal gets its width from a call that returns a range,
`RangePeer <../../../Compiler/Frontend/src/semantic/operators/ranges.co>`_
saves the result for the `membership checker
<../../../Compiler/Frontend/src/semantic/operators/membership.co>`_.
This keeps the checker from applying the call's effects twice.
See the `range membership test
<../../../Compiler/Tests/Frontend/Driver/range-is-membership.co>`_.

Short-circuit operators
-----------------------

For ``&&``, ``||`` and ``?:``, the `short-circuit checks
<../../../Compiler/Frontend/src/semantic/operators/short_circuit.co>`_
track which writes and jumps can reach the next expression.
When both operands are available for ordinary binary dispatch,
``BinaryOperands`` pairs their types with the source site and the left
operand's type hint. If overload selection needs a conversion on
both sides, each selector sees the original type of its peer. The
`operator context test <../../../Compiler/Tests/Frontend/Driver/operator-context-values.co>`_
checks conversion order and counts calls to a fallback.

`Frontend <index.rst>`__
