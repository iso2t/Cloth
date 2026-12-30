.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Constant evaluation
===================

The same function, `evaluateConstant
<../../../Compiler/Frontend/src/semantic/constants/evaluation.co>`_, answers
two questions. Is a required initializer constant? Can the checker prove the
value of an ordinary expression? In both cases the `ConstantContext
<../../../Compiler/Frontend/src/semantic/constants/evaluation/context.co>`_
pairs the body's checked facts with the source unit that owns the syntax.

If an operand is unknown, the `evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/dispatch.co>`_
returns ``null`` for a speculative check. For a required initializer it
reports the innermost failing expression unless a more specific diagnostic
already explains the failure.

The `binary evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/binary.co>`_
short-circuits ``&&`` and ``||`` before visiting the right operand. The `named
constants test
<../../../Compiler/Tests/Frontend/Driver/named-constants.test>`_ includes
`initializers
<../../../Compiler/Tests/Frontend/Driver/Inputs/constants/main.co>`_ that skip
division by zero and a call to a runtime function.

Floating-point precision
------------------------

Each program owns a `floating-point evaluator
<../../../Compiler/Frontend/src/semantic/constants/floats.co>`_. Checking and
lowering reuse its native buffer for parsing, limits, arithmetic and
conversions. During parsing one allocation holds the normalized ASCII
spelling, a terminating zero and any custom-width result. The result occupies
the first bytes, up to 8,192 for a 65,536-bit value. The `decimal converter
<../backend/Numbers.rst>`_ can reread the spelling while refining a rounding
decision.

Copy each saved result into the constant's own ``FloatValue.bits`` array
before the next operation overwrites the buffer. The `compiler contract test
<../../../Compiler/Tests/Frontend/Driver/compiler-contracts.co>`_ reads a
saved sum after a resize, a failed conversion and destruction of the
evaluator.

`Frontend <index.rst>`__
