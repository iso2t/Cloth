.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Expressions and match patterns
==============================

The `expression parser <../../../Compiler/Frontend/src/parser/subs/expression_parser.co>`_
starts with a `prefix or primary expression
<../../../Compiler/Frontend/src/parser/subs/expressions/prefix.co>`_.
The `postfix parser <../../../Compiler/Frontend/src/parser/subs/expressions/postfix.co>`_
attaches member access, indexing and matches before the
`infix parser <../../../Compiler/Frontend/src/parser/subs/expressions/infix.co>`_
applies operator precedence. For ``n is low + 1..=high << 1``, the
`type test parser <../../../Compiler/Frontend/src/parser/subs/expressions/type_tests.co>`_
parses the right side of ``is`` at range precedence. If the outermost
operator is not a range, it rewinds to the start of the operand.
See the `precedence test
<../../../Compiler/Tests/Frontend/Parser/precedence.co>`_.

Quantified comparisons
----------------------

In ``next() == |(0, limit())``, the parser must preserve a single call to
``next``. A ``QuantifiedComparison`` stores the source expression once. The
`pattern parser
<../../../Compiler/Frontend/src/parser/subs/expressions/patterns.co>`_ builds
its second child by joining comparisons with short-circuit ``||`` or ``&&``
nodes.

The `comparison checker
<../../../Compiler/Frontend/src/semantic/expressions/conditions.co>`_ links
each ``ComparisonSubject`` to the original expression in the local reference
table. Each comparison can then select its own overload and operand contexts.
Lowering saves the value before the first test and restores the enclosing
subject after a nested comparison. A write to the original slot can invalidate
a presence check on that slot while leaving the captured value unchanged. See
the `parser fixture
<../../../Compiler/Tests/Frontend/Parser/quantified-comparisons.co>`_ and
`checking examples
<../../../Compiler/Tests/Frontend/Semantic/quantified-comparisons.test>`_.

Match conditions and coverage
-----------------------------

The `match parser <../../../Compiler/Frontend/src/parser/subs/expressions/matches.co>`_
puts the subject first in a ``MatchExpression``, followed by test and body
pairs and an optional unguarded ``when _`` body. ``firstTest()`` and ``isArm()`` let
conditional visitors skip the subject and distinguish tests from results.
For a named match, ``MatchSubject`` wraps the operand and carries the
binding name. Check the operand in the outer scope, then bind the value
once in a scope shared by the tests and arm bodies.

Each ``MatchPattern`` wraps a comparison against a ``ComparisonSubject``.
The parser combines a pattern and its guard with a short-circuit ``&&``.
Its right operand is a ``GroupExpression`` marked with ``|`` so the
checker can identify the guard. For a guarded wildcard that group is
the entire test. A direct jump uses the ordinary statement node as
the arm body. See the `match parser fixture
<../../../Compiler/Tests/Frontend/Parser/match-expressions.co>`_.

The `coverage checker <../../../Compiler/Frontend/src/semantic/control_flow/match_patterns.co>`_
tracks which values each pattern certainly accepts and which it might
accept. A guard contributes no guaranteed coverage. If earlier arms
already cover every possible input to a later arm, that arm is
unreachable. After the last arm, any uncovered input is an error,
including in a statement. See the `match checking examples
<../../../Compiler/Tests/Frontend/Semantic/match-cases.test>`_.

`Frontend <index.rst>`__
