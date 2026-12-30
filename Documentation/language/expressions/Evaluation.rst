.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Expression evaluation
=====================

In ``read() + next() * 2``, Cloth calls ``read()`` first, then ``next()``. It
multiplies the result of ``next()`` by two before adding. Operator precedence
determines which values to multiply. Evaluation order determines which call
runs first.

Evaluation and updates
----------------------

Three built-in operators can skip their right operand. In ``a && b``, Cloth
evaluates ``b`` only if ``a`` is true. In ``a || b``, it evaluates ``b`` only
if ``a`` is false.

In ``a ?: b``, Cloth evaluates ``b`` only if ``a`` is absent. A present
``false``, ``0.0`` or ``'\0'`` skips the fallback.

An `operand context <../operators/Overloading.rst#operand-contexts>`__ can
supply a boolean for ``&&`` or ``||`` or a nullable value for ``?:``.
Skipping an operand also skips its context. When concatenating strings,
Cloth converts the left operand before evaluating the right one.

An `overloaded binary operator <../operators/Overloading.rst>`_ evaluates
both operands. An `assignment guard <../guards/Assignments.rst>`_ runs
before selecting the destination or computing the new value.

Order by construct
------------------

* A `call <../functions/Arguments.rst#evaluation-order>`_ evaluates the
  receiver, explicit arguments and omitted defaults in that order.
* An `indexed access <Indexing.rst>`_ evaluates the receiver before
  the index. A single indexed write checks the destination first.
* A `multiple assignment <../bindings/MultipleAssignment.rst>`_ computes
  results before selecting the destinations.
* A `pipeline <Pipelines.rst>`_ evaluates its input once before starting
  the first stage.
* A `match <../control-flow/Match.rst>`_ evaluates the subject once.
  Only the selected arm runs.

`Expressions <index.rst>`__
