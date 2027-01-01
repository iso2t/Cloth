.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Direct calls and results
========================

For a program whose ``main`` calls an imported ``identity``, one object
contains both functions. ``main`` has external linkage and the helper has
internal linkage. `ProgramLowering.run
<../../../Compiler/Backend/src/program_lowering.co>`_ starts with the
checked entry point and follows selected calls. Declaring each LLVM
function before lowering its body lets recursive calls use the same
declaration. See the `object-file example
<../../compiler/driver/Linking.rst#functions-in-another-file>`_.

The `entry point code <../../../Compiler/Backend/src/program/entry.co>`_
wraps a Cloth ``main`` when it takes arguments or needs a different
return type for the native entry point. For a library, it queues the
exported functions and their default argument helpers.

Each `FunctionLowering <../../../Compiler/Backend/src/lowering/function.co>`_
borrows the module's LLVM builder for one body. For an ordinary function,
it `binds the parameters <../../../Compiler/Backend/src/lowering/parameters.co>`_,
checks the precondition if present and lowers the body.

On entry to a block, the lowerer saves a mark in both the
`BindingTable <../../../Compiler/Backend/src/lowering/storage/bindings.co>`_
and the `OwnershipStack <../../../Compiler/Backend/src/lowering/ownership/scope.co>`_.
At the end of the block it releases owners in reverse order and restores
the previous bindings. An `early return
<../../../Compiler/Backend/src/lowering/returns.co>`_ emits cleanup for
that exit while keeping the stack intact for other branches.

Signatures and arguments
------------------------

The `declaration code
<../../../Compiler/Backend/src/program/declarations.co>`_ looks up a checked
body before building its LLVM signature. The lookup also accounts for
primitive receivers, default parameter indices and calls that pass aggregates
by slot.

The `function table <../../../Compiler/Backend/src/program/functions.co>`_
records the declaration before queuing a local body. Calls into other native
libraries need only a declaration. Each queue entry has a ``BodySource``
variant. ``lowerBody`` matches it to lower a declared body, generate an
equality function or emit an enum initializer.

A cursor advances through the queue so later bodies can still find earlier
primitive methods and enum initializers. When an enum field needs an
initializer, cases that share a default expression reuse the same function.
Each read calls it to produce a fresh value. See the
`enum payload test <../../../Compiler/Tests/Frontend/Driver/enum-payload.test>`_.

For a generated equality function, the table records the concrete type,
the requesting body and the comparison site. This lets the comparison
resolve a type argument private to the caller, even when the generic
struct or variant comes from another source module. The
`generic variant test
<../../../Compiler/Tests/Frontend/Driver/variants-generic.co>`__ exercises
this with an imported ``Either`` and a local ``Step<int>``.

Each closed callable uses its ``GenericInstance`` signature and body facts
for names, expressions, control flow, and nested calls. The enclosing type
instance supplies field types, base types, and primary constructor
initializer facts.

Constructor guarantees store a separate checked signature on the enclosing
instance so their defaults can reference the guarantee's own parameters. See
the `frontend specialization records
<../../../Compiler/Frontend/src/semantic/checked/instances.co>`_.

For each `call <../../../Compiler/Backend/src/lowering/calls.co>`_,
the `call plan <../../../Compiler/Backend/src/lowering/calls/plan.co>`_
selects the calling convention and captures any function pointer.
Lowering evaluates the `receiver
<../../../Compiler/Backend/src/lowering/calls/receiver.co>`_ before the
`written arguments <../../../Compiler/Backend/src/lowering/calls/arguments.co>`_.
It evaluates those arguments in source order and stores their values in
the checked parameter slots.

The selected declaration owns the `defaults
<../../../Compiler/Backend/src/lowering/calls/defaults.co>`_. Lowering visits
omitted parameters in order. Each default is an internal function receiving
the preceding parameter values. Its body uses the declaring scope, and
recursive calls reuse the same LLVM declaration. See the
`function ABI implementation <../../../Compiler/Backend/src/function_abi.co>`_.

Receivers and borrowed storage
------------------------------

A direct struct method receives the address of its receiver, an owner and an
access mode. In programs with type guards, it also receives a pointer to the
enclosing checks. Mutable storage lends its address for the call. A value
expression supplies a temporary copy.

For a cell in a growable array, each indexed buffer contributes a record in
the caller. It contains the buffer's generation and parent owner. Validating
the receiver checks these generations, the enclosing object and permission to
access it during destruction. These checks also apply when a method forwards
its receiver or passes a field by reference. Defaults and directly selected
operators use the same receiver ABI. See the `linked specialization and
borrowed-receiver tests
<../../../Compiler/Tests/Frontend/Driver/generic-specialization.test>`_.

What a borrowed address carries
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Cloth pointers and reference parameters occupy one target word. Standalone
programs can use a raw address when the borrow requires no runtime checks.
Otherwise the word points to a local record containing the address of the
slot.

For object fields the record also carries the owner handle and permission to
access the field during destruction. For growable array elements it carries
the buffer address as an integer and the borrow generation. Each enclosing
growable buffer has its own record in the owner chain.

A structural change that invalidates the cells retires the generation.
Checking both address and generation detects a stale borrow even when a new
allocation reuses the address. A fixed-size local array keeps its cells in
place.

A native interface with borrowed parameters uses the full version 3
record. It includes pointers to a numeric binding's range and the
invariants of the enclosing values. Returning
or forwarding a caller's pointer passes the original record. Its storage
lives in the frame that captured the address. See the `storage borrow test
<../../../Compiler/Tests/Frontend/Driver/storage-references.test>`_.

Reusing records in a loop
~~~~~~~~~~~~~~~~~~~~~~~~~

A borrow site outside a loop uses one record in the function's entry block.
Inside a loop, an earlier call argument or assignment destination may still
need the original record after a later expression changes the pointer
variable.

For object fields and array elements, `livePointers
<../../../Compiler/Backend/src/lowering/storage/references.co>`_ collects the
pointers held by local bindings and expressions still being evaluated. The
site reserves a stack record for each of these pointers plus one spare. It
selects a record that no saved pointer names. Each nested owner or invariant
link uses the same index in its own table.

Each iteration reuses these records. The borrow sites, pointers in scope and
expression nesting bound the stack space. See `borrow record construction
<../../../Compiler/Backend/src/lowering/storage/borrows.co>`_, the
`single-record IR test
<../../../Compiler/Tests/Frontend/Driver/fixed-array-borrow-record.co>`_ and
the `reference invalidation tests
<../../../Compiler/Tests/Frontend/Driver/reference-invalidation.test>`_.

Return values and the entry point
---------------------------------

Zero results use LLVM ``void``, one uses its value type, and several use an
LLVM struct in declaration order. A grouped write captures the source values
before changing any destination. Growable results transfer independent
buffers to the caller, which registers each for cleanup.

For a deferred read, lowering uses the checked block and result index. Each
return in that block branches to the read's continuation after preserving
the results and releasing block-local owners. The enclosing function's
locals remain available on the next read. See the `linked call and result
tests <../../../Compiler/Tests/Frontend/Driver/call-results.test>`_.

Lowering `result propagation
<../../../Compiler/Backend/src/lowering/variants/propagation.co>`_ branches
inside the current callable. It captures the subject once using the same
storage rules as a variant match. The ``Ok`` branch yields the payload.
The ``Err`` branch builds the outgoing variant with its own layout, since
the two success types can have different sizes and alignment. Only the
active error record is shared between those layouts. The ordinary return
path protects the error before cleaning up pending arguments and locals.

The external C ``main`` adapts host arguments and exit status when the
Cloth signature requires it. Calls from Cloth use the original
signature. The runtime keeps argument bytes alive until the entry
returns, including after a Cloth array copy or resize. See the
`argument runtime <../../../Compiler/Runtime/src/arguments.c>`_ and
`process status cases <../../../Compiler/Tests/Frontend/Driver/entry-arguments.test>`_.

`Backend <index.rst>`__
