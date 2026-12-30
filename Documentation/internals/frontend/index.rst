.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Frontend
========

An imported call such as ``identity(42)`` crosses two file scopes.
The frontend resolves the name, checks the signature and records
which parameter receives ``42``. The backend receives those decisions
alongside the syntax tree in a ``CheckedProgram``.

From source to names
--------------------

* `Source files, tokens and trees <Source.rst>`__ — Who owns the text of a diagnostic?
* `Expressions and match patterns <Parsing.rst>`__ — How the parser represents a shared subject.
* `Imports and paths <Imports.rst>`__ — Load sources, bind selections and resolve re-exports.
* `Symbols and scopes <Symbols.rst>`__ — Store declarations, nested types and qualified names.
* `Types and signatures <Types.rst>`__ — Resolve types before checking bodies.

Inside a body
-------------

* `Body checking and specialization <Bodies.rst>`__ — Bind parameters, check defaults and select instances.
* `Bindings and assignment <Bindings.rst>`__ — Track the sources of grouped writes.
* `Guards and contracts <Guards.rst>`__ — Preserve conditional effects, preconditions and invariants.
* `Expressions and operators <Expressions.rst>`__ — Resolve an expression and its results.
* `Overload resolution <Overloads.rst>`__ — Bind arguments, infer types and compare candidates.
* `Pipelines <Pipelines.rst>`__ — Preserve evaluation order and ownership through placeholders.
* `Bit slices <BitSlices.rst>`__ — Validate coordinates and capture the selected range.

Facts used by later stages
--------------------------

* `Borrows and object lifetimes <Lifetime.rst>`__ — Check storage paths, escapes and aliases.
* `Constant evaluation <Constants.rst>`__ — Evaluate expressions at the selected widths.
* `Library intrinsics <Library.rst>`__ — Bind primitive members and check format patterns.
* `The checked program <Program.rst>`__ — Find facts by body, instance and syntax node.
* `Backend <../backend/index.rst>`__ — Follow a checked call into LLVM IR.

`Compiler internals <../index.rst>`__
