.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Body checking and specialization
================================

The `body pass <../../../Compiler/Frontend/src/semantic/bodies.co>`_ first
follows `references to type-qualified constants
<../../../Compiler/Frontend/src/semantic/body/constants.co>`_ so a cycle
points to the reference that closes it. It checks operators before other
declarations because an earlier caller may need an `inferred operator result
<../../../Compiler/Frontend/src/semantic/body/operators.co>`_. After checking
declarations and validating generic templates, it processes concrete
specializations. Checking one specialization can add more to the queue.

`BodyCheckState <../../../Compiler/Frontend/src/semantic/checked_program.co>`_
tracks each declaration and specialization independently. A body starts
as ``Unchecked``. While it is ``Checking``, a request for its constant
value, borrow source or inferred operator result can reveal a cycle.
If a caller needs a specialization early, the pass skips its queue entry
once it is ``Checked``. In the `operator tests
<../../../Compiler/Tests/Frontend/Semantic/operator-cases.test>`_,
the ``+`` operator on ``Gauge`` has separate bodies for ``int<8>`` and
``int<16>``. A second call at ``int<8>`` reuses the inferred result type.

The function `bodyFor
<../../../Compiler/Frontend/src/semantic/body/checking.co>`_ creates a `Body
<../../../Compiler/Frontend/src/semantic/body_checker.co>`_ with two IDs. Use
``context`` for the declaration whose scope supplies the names. Use ``body``
for the `specialized types
<../../../Compiler/Frontend/src/semantic/body/types.co>`_ and expression
facts.

Even after an unconditional jump, the checker resolves names in unreachable
operands. It can save the `exit flow
<../../../Compiler/Frontend/src/semantic/body/flow.co>`_ before checking an
operand and restore it afterward. Writes and jumps in that operand then have
no effect on the exit.

Local bindings and receivers
----------------------------

`Local bindings <../../../Compiler/Frontend/src/semantic/body/bindings.co>`_
carry identity and lifetime information. The checker also tracks
`array dimensions and type metadata
<../../../Compiler/Frontend/src/semantic/body/values.co>`_ when known.
The `narrowing rules <../../../Compiler/Frontend/src/semantic/body/narrowing.co>`_
associate each proof with a `storage path
<../../../Compiler/Frontend/src/semantic/body/paths.co>`_. For example, if
``items[2] != null`` holds for a local array, the
`write checker <../../../Compiler/Frontend/src/semantic/body/writes.co>`_
keeps the proof after ``items.removeAt(3)``. It discards the proof after
``items.removeAt(0)`` because the indices have shifted. See the
`array slot test <../../../Compiler/Tests/Frontend/Driver/array-slot-presence.co>`_.

The `callable checker <../../../Compiler/Frontend/src/semantic/body/callables.co>`_
checks each `parameter default
<../../../Compiler/Frontend/src/semantic/body/parameters.co>`_ before binding
that parameter. Earlier parameters are already in scope. The declaration's
`access rules <../../../Compiler/Frontend/src/semantic/body/access.co>`_
apply even when every caller supplies the argument explicitly.
`Primary constructors <../../../Compiler/Frontend/src/semantic/body/constructors.co>`_
keep the header parameters in scope for parent arguments and field
initializers. For an `enum payload
<../../../Compiler/Frontend/src/semantic/body/enum_payloads.co>`_, a constant
expression can request one field without evaluating the other fields of
the same case.

The `member checker
<../../../Compiler/Frontend/src/semantic/expressions/members.co>`_ resolves the
`receiver <../../../Compiler/Frontend/src/semantic/expressions/members/receivers.co>`_
before looking up a field, provider or method. For a state-qualified call,
`MemberLookup <../../../Compiler/Frontend/src/semantic/expressions/members/lookup.co>`_
keeps the host type and the state qualifier so the
`method checker <../../../Compiler/Frontend/src/semantic/expressions/members/methods.co>`_
can select the right state methods.

Checking a call
---------------

The `call checker <../../../Compiler/Frontend/src/semantic/expressions/calls.co>`_
keeps the chosen declaration and its specialized body together in a
`SelectedCall <../../../Compiler/Frontend/src/semantic/expressions/calls/specialization.co>`_.
It `records the mapping
<../../../Compiler/Frontend/src/semantic/expressions/calls/dispatch.co>`_
from arguments to parameters. Arguments run in written order, even when
named arguments appear in a different order from the parameters. A nested call can
write through a `borrow <../../../Compiler/Frontend/src/semantic/body/borrows.co>`_.
After checking the arguments, verify that the method's
`receiver proofs <../../../Compiler/Frontend/src/semantic/body/receivers.co>`_
still hold.

Generic instances
-----------------

At a generic call, the `overload checker
<../../../Compiler/Frontend/src/semantic/expressions/overloads.co>`_ runs
`type inference
<../../../Compiler/Frontend/src/semantic/generics/inference.co>`_ separately
for each candidate. After selection, `completeTypes
<../../../Compiler/Frontend/src/semantic/expressions/overloads/completion.co>`_
applies any remaining defaults and checks the type arguments against their
bounds.

A single syntax node can have a different type or call target in each
specialization. For instance, ``value::type`` in a generic function has one
syntax node. Each instance records its receiver type in the facts for its
own body. A separately declared state can similarly select different members
for each class that attaches it.

Lifetime analysis and lowering must read the selection for the body or state
attachment they are processing. See `generic instance checking
<../../../Compiler/Frontend/src/semantic/generics/instances.co>`_ and the
`provider specialization test
<../../../Compiler/Tests/Frontend/Driver/generic-specialization.test>`_.

`Frontend <index.rst>`__
