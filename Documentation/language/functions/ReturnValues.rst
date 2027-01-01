.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Return values
=============

A function can return zero, one or several values. The types after ``fn``
specify the number, order and type of its results.

.. code-block:: text

   fn<int, int> neighbors(int n) = n - 1, n + 1;

   pub fn<int> main() {
       int low, int high = neighbors(7);
       return high - low;
   }

The call produces ``6`` and ``8``. The declaration assigns the first
result to ``low`` and the second to ``high``. The program returns ``2``.

Leaving a function
------------------

In a block, use one ``return`` with a comma-separated list of results,
as in ``return low, high;``. A `jump guard
<../guards/Jumps.rst>`_ applies to the whole list.
In ``return low, high |ready|;``, Cloth tests ``ready`` before evaluating
either expression.

Every path that reaches the end of a function with declared results must
return those results. A function with no results can end at its closing
brace or leave early with ``return;``.

When an ``if`` or a match supplies values, each branch that continues must
produce the same number of results with compatible types. A branch that
returns from the enclosing function has no results to pass on.

Receiving results
-----------------

A call can stand alone as a statement or supply a whole declaration,
assignment or `grouped update <../bindings/MultipleAssignment.rst#grouped-updates>`_.
For instance, ``x, y += velocity();`` calls ``velocity`` once and adds
one result to each coordinate. Each expression within a comma-separated
list must itself supply a single value.

Use ``_`` to `discard a position
<../bindings/Variables.rst#receiving-several-results>`_. A
`deferred binding <../bindings/DeferredBindings.rst>`_
can compute results again on each read. See also `Returning ownership
<../ownership/ReturnValues.rst>`_.

Returning a recoverable error
-----------------------------

In a function or method returning a single ``std::Result<U, E>``,
``std::try(expr)`` accepts one ``std::Result<T, E>``. It evaluates ``expr``
once. The ``Ok`` path continues with a ``T`` and still needs a return on
every path to the end of the body. The ``Err`` path returns the error
immediately, skipping any remaining arguments and the surrounding call.
Both error types must be identical. Use a match to translate between them.

Propagation requires a place where control can leave the current callable.
It is unavailable in parameter defaults, callable guards, type invariants,
initialization before the object is complete, and deferred bindings.
At the entry point, match the result of a helper to choose an exit status.

A statement that silently discards a standard result produces ``C3167``.
Handle it, return it or explicitly discard it with ``_ = operation();``.
See `results <../../stdlib/results/index.rst>`__ for examples.

`Functions <index.rst>`__
