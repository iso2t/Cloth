.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Lowering pipelines
==================

In the `evaluation order example
<../../language/expressions/Pipelines.rst#evaluation-order>`_, the
first call to ``next`` supplies the second argument of ``pair``.
Inspect ``@cloth.order`` in the IR from the `pipeline driver test
<../../../Compiler/Tests/Frontend/Driver/pipeline.co>`_.

.. code-block:: sh

   cloth --kind executable --src Compiler/Tests/Frontend/Driver/pipeline.co \
       --emit llvm-ir -o build/pipeline.ll

The two calls to ``next`` produce separate SSA values. The call to ``pair``
uses them in reverse order. The pipeline needs no runtime helper.

In `pipeline lowering
<../../../Compiler/Backend/src/lowering/expressions/captures.co>`_, lower
child 0 of the `checked pipeline <../frontend/Pipelines.rst>`_ once. Stop if
that expression transferred control. Save the enclosing
``FunctionLowering.pipelineInput``, install the captured value and lower
child 1. Each ``PipelineInput`` reads this value. Restore the enclosing
value before continuing. Match and comparison subjects have separate storage
so they can nest inside a stage.

When boxing a numeric input, ``numericBinding`` follows
``CheckedProgram.valueSource`` to find the original declaration's bounds.
The box takes its value from the capture. In ``x |> saved(change(x), _)``
the box carries the old value and its constraint even after ``change``
writes to ``x``. See the `pipeline context tests
<../../../Compiler/Tests/Frontend/Driver/pipeline-context.co>`_.

Lifetime of the captured input
------------------------------

Mark the `ownership stack <../../../Compiler/Backend/src/lowering/ownership/scope.co>`_
before evaluating the input. When the last temporary added since that mark
owns the exact result, use its value directly. Its cleanup slot stays live
through the stage, including a skipped call or an early exit. The argument
still follows the usual parameter passing rules. The
`capture test <../../../Compiler/Tests/Frontend/Driver/pipeline-captures.co>`_
checks the generated copies for a string, a struct and a growable array.

For borrowed inputs, use `snapshot <../../../Compiler/Backend/src/lowering/arrays/storage.co>`_
before the receiver or other arguments can change a buffer. For example,
in ``meter.samples |> first(meter.replace(), _)`` the call reads the
original elements even though ``replace`` overwrites the first one.
``holdPointer`` keeps a borrowed pointer's descriptor available until
``releasePointers`` restores the previous mark. See the
`buffer and control flow tests <../../../Compiler/Tests/Frontend/Driver/pipeline-flow.co>`_.

When a pipeline initializes a class binding, ``valueSource`` identifies
the final stage. If it produced the only temporary owner, the binding
can keep that slot directly.

For an owned class argument, ``temporaryObjectOwner`` finds the
producer's cleanup slot through ``ownerSource``. The `dispatch code
<../../../Compiler/Backend/src/lowering/calls/dispatch.co>`_ calls
`passArguments <../../../Compiler/Backend/src/lowering/ownership/arguments.co>`_
to transfer ownership. If a guarded receiver is absent or an argument jumps
out of the call, the caller still cleans up that slot. The
`ownership test <../../../Compiler/Tests/Frontend/Driver/pipeline-ownership.co>`_
checks the order and number of destructor calls on these paths.

`Backend <index.rst>`__
