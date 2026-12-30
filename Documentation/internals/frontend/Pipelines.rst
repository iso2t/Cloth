.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Checking pipelines
==================

In ``next(cursor) |> pair(next(cursor), _)`` the two calls to ``next``
must stay in source order. The `stage parser
<../../../Compiler/Frontend/src/parser/subs/pipeline_parser.co>`_ keeps
the first call as child 0 of a ``PipelineExpression``. Child 1 is the
ordinary call to ``pair``. Its last argument is a ``PipelineInput`` leaf
at the written underscore. These separate spans let a diagnostic point
to both ends of a type mismatch. See the `pipeline tree
<../../../Compiler/Tests/Frontend/Parser/pipeline.co>`_ and
`placeholder diagnostics <../../../Compiler/Tests/Frontend/Parser/pipeline-errors.test>`_.

After an input, ``{`` followed by ``|>`` starts a braced pipeline at the
same precedence as ``|>``. Both spellings produce one ``PipelineExpression``
per stage. The final node spans the closing brace, while its second
child ends at the stage itself. The token immediately before that
child's ``firstToken`` is the corresponding ``|>`` in either spelling.

The parser opens a new placeholder scope for each right operand and
restores the enclosing scope after a nested stage. ``SourceUnit.callInput``
inspects the immediate receiver and arguments of a call. It unwraps a
named argument or a state qualifier to find the placeholder's child
index. For a match, ``matchOperand`` unwraps an optional ``MatchSubject``.

Binding the input
-----------------

The `argument checker
<../../../Compiler/Frontend/src/semantic/expressions/calls/operands.co>`_
can use the destination and parameter types to check the input before
any arguments written to the left of ``_``. For a method,
`pipelineHint <../../../Compiler/Frontend/src/semantic/expressions/call_hints.co>`_
can obtain a parameter type from a unique signature without evaluating
the receiver. It follows declared method results, indexed elements
and conditional arms with a common type. Array methods use the same
element and ``usize`` parameter types as ordinary calls.

The `pipeline checker
<../../../Compiler/Frontend/src/semantic/expressions/pipeline.co>`_ uses
``capturePipelineInput`` to check for one result and record a local
reference from the placeholder to the input in the current body.
Visiting the argument then reads its saved type. For a generic array
parameter, inspect the original literal for element types. If a later
argument fixes the type of ``[]``, record the concrete type on the
placeholder, any enclosing groups and the literal itself. Lowering
needs that type before it visits the stage.

Control flow and ownership
--------------------------

When the input transfers control, the checker saves the flow at that
exit and still checks the receiver and arguments. It then restores the
saved flow so unreachable writes and jumps cannot affect another path.
For example, a ``break`` in an argument after a returning input cannot
provide a way out of a loop. See the `control flow tests
<../../../Compiler/Tests/Frontend/Driver/pipeline-flow.co>`_.

Use ``CheckedProgram.valueSource`` to trace identity and ownership.
For instance, a constructor passed through ``_`` still supplies an
owner. The placeholder itself has no storage to lend to a reference
parameter. A pointer value retains its original lifetime. The
`pipeline evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/branches.co>`_
saves the input as a ``ConstantArgument`` keyed by the same source node
for the duration of the stage. See the `pipeline checking cases
<../../../Compiler/Tests/Frontend/Semantic/pipeline.test>`_ and
`Lowering pipelines <../backend/Pipelines.rst>`_.

`Frontend <index.rst>`__
