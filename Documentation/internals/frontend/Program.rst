.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

The checked program
===================

`CheckedProgram <../../../Compiler/Frontend/src/semantic/checked_program.co>`_
runs the semantic passes and exposes their results to lowering. It holds
the symbol table, target pointer width and, for an executable, the
`entry point <../../../Compiler/Frontend/src/semantic/checked/entry.co>`_.
Keep the source units alive through lowering.

Ordinary bodies use their symbol IDs. The `instance table
<../../../Compiler/Frontend/src/semantic/checked/instances.co>`_ assigns later
IDs to specializations in discovery order. Each body has its own
`signature <../../../Compiler/Frontend/src/semantic/checked/declarations.co>`_.

The `dispatch code <../../../Compiler/Frontend/src/semantic/checked/dispatch.co>`_
tracks both virtual calls and concrete receivers so either can appear
first. It uses the receiver's `type hierarchy
<../../../Compiler/Frontend/src/semantic/checked/types.co>`_ and
`state selections <../../../Compiler/Frontend/src/semantic/checked/states.co>`_
to find the implementation to specialize.

Looking up expression facts
---------------------------

The `fact table <../../../Compiler/Frontend/src/semantic/checked/facts.co>`_
indexes each ``Fact`` by body context and ``NodeId`` so different instances
can share the same syntax. A repeated check updates the expression result
for that site. Calls and local uses retain their first resolution.
The index also records whether the object was known to be live at that
read. The underlying arrays keep discovery order for passes that visit
all records. The
`body facts test <../../../Compiler/Tests/Frontend/Driver/body-facts.co>`_
exercises a shared call and a narrowed read at several concrete types.

Can the next statement run?
---------------------------

A ``void`` call can finish without producing a value. A call to
``std::exit(7)`` never returns. To distinguish the two, ``ExpressionInfo``
records both the ordered results and whether execution can fall through. The
checker identifies termination from the intrinsic on the selected declaration.

The body facts also identify the target of a jump, the operation selected for
a ``for`` loop and any receiver checks needed after evaluating arguments or an
assignment's right-hand side. See the `compile-time condition checks
<../../../Compiler/Frontend/src/semantic/checked/constants.co>`_ and the
`body-checking tests
<../../../Compiler/Tests/Frontend/Semantic/body-overload.co>`_.

Variant cases
-------------

The symbol table gives each case its own symbol and a declaration-order
ordinal. The case signature holds its field names and types in order.
The `variant queries
<../../../Compiler/Frontend/src/semantic/checked/variants.co>`__
specialize those types with the enclosing variant's arguments. The
backend can then treat each payload as an internal record identified
by the case symbol and the concrete variant type.

For a case constructor, ``ExpressionInfo.target`` identifies the case.
The checker records a field index for each argument if their order
differs from the declaration. The `pattern checker
<../../../Compiler/Frontend/src/semantic/control_flow/variant_patterns.co>`__
records the same case symbol on a test and adds the payload bindings
to the arm's scope before checking the guard. Coverage uses ordinals
for whole cases and tracks absence separately. The
`payload coverage checker
<../../../Compiler/Frontend/src/semantic/control_flow/variant_coverage.co>`__
keeps unguarded rows for each case. For a nested case it replaces the
tested column with the case's fields. A row is reachable if it covers
a combination left open by earlier rows. A case is complete when a row
of wildcards would be unreachable. See the
`semantic cases <../../../Compiler/Tests/Frontend/Semantic/variants-cases.test>`__.

`Frontend <index.rst>`__
