.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Overload resolution
===================

`CallCandidates <../../../Compiler/Frontend/src/semantic/expressions/arguments.co>`_
holds the declarations under consideration at a call site. Each
`OverloadCandidate <../../../Compiler/Frontend/src/semantic/expressions/overloads/candidates.co>`_
describes one declaration. For ``Cell::new(28)``, the constructor
supplies the parameters and ``Cell`` supplies the generic scope.
See the `constructor inference test
<../../../Compiler/Tests/Frontend/Driver/constructor-inference.co>`_.

Variadic arguments
------------------

For an ordinary variadic parameter, the `matcher
<../../../Compiler/Frontend/src/semantic/expressions/overloads/matching.co>`_
first tries to bind a single array directly. If it retries by collecting
the trailing arguments into an array, it starts with fresh type arguments.
`Argument inference
<../../../Compiler/Frontend/src/semantic/expressions/overloads/inference.co>`_
uses typed arguments before literals. For a call such as ``take(read())``,
the `nested call checker
<../../../Compiler/Frontend/src/semantic/expressions/overloads/nested_calls.co>`_
can try each parameter type as the expected result of ``read()`` without
specializing it. See the `generic inference cases
<../../../Compiler/Tests/Frontend/Semantic/generic-instances-cases.test>`_.

Ranking matches
---------------

The matcher returns a ``MatchResult`` for each candidate. Only the
``Viable`` case carries a ``Match`` with an argument mapping, inferred
types, a variadic collection slot and a `conversion score
<../../../Compiler/Frontend/src/semantic/expressions/overloads/conversions.co>`_.

The other cases explain why a candidate failed. ``PointerMismatch`` carries
the index of the first rejected pointer in source order. If every candidate
with a valid placement fails that check, the diagnostic highlights the
argument that ruled out the last remaining candidate. An ordinary argument
mismatch takes precedence over a pointer rejection from another candidate.
The `diagnostic tests
<../../../Compiler/Tests/Frontend/Semantic/diagnostic-output.test>`_ check
both the message and the source location.

`Overload selection
<../../../Compiler/Frontend/src/semantic/expressions/overloads/selection.co>`_
prefers direct binding, then ordinary variadic collection, then
`console formatting
<../../../Compiler/Frontend/src/semantic/expressions/overloads/console.co>`_.
Within each group, a lower score wins. Fewer omitted defaults break
a tie only when the supplied arguments have the same parameter types.
See the `variadic call test
<../../../Compiler/Tests/Frontend/Driver/variadic-parameters.test>`_.

`Frontend <index.rst>`__
