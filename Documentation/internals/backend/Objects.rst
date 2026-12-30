.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Class instances and ownership
=============================

LLVM represents each class or interface reference as an ``i64`` handle on
both targets. An array copy therefore retains each instance's identity
while its destination gets independent cells. The `handle lookup
<../../../Compiler/Backend/src/lowering/objects/value.co>`_ returns zero
for an absent reference. The `object comparison pass
<../../../Compiler/Backend/src/lowering/objects/equality.co>`_ compares
handles for ``===`` without accessing either instance. Array equality
consults the checked element operator selection.

Construction evaluates the checked arguments and defaults, allocates one
instance, and passes its handle as a hidden parameter through constructor
delegation.

The concrete base occupies the prefix of the instance's storage. The `class
constructor <../../../Compiler/Backend/src/lowering/objects/construction.co>`_
calls the parent constructor first and initializes the remaining fields in
declaration order. Once the fields are ready, it evaluates the initial state's
payload and runs its entry hook, if present.

Lowering checks the combined field sizes and alignment padding against the
target's addressable size before emitting the allocation. Fixed array
backing storage inside a stored aggregate belongs to the instance. Growable
fields own their buffers. See `class layout and callbacks
<../../../Compiler/Backend/src/class_objects.co>`_.

Registering owners
------------------

The `ownership stack
<../../../Compiler/Backend/src/lowering/ownership/scope.co>`_ records both
class owners and buffers. An entry-block slot holds the generation-checked
handle separately from the binding's value. Zero means that this slot has
nothing to destroy. The registry records the address of the current owner slot
as an identity and never reads through that address.

Destruction retires the handle. The registry increments the slot generation
on retirement. A cleanup slot holding the old handle cannot affect the next
occupant.

For ``std::move(local)`` on a class instance, ``clothRtObjectMove`` checks
the live handle against the local's cleanup slot and the registry's
binding. It clears that slot and transfers the handle to a temporary slot
in one registry operation. Constructors, stores, returns and statement
cleanup then follow their usual paths. The `class move tests
<../../../Compiler/Tests/Frontend/Driver/class-moves.test>`_ cover both
local moves and moves of results returned by a later declaration.

Calls and member moves
----------------------

The caller keeps a new or moved instance in a temporary slot while evaluating
arguments and defaults. Just before dispatch, ``clothRtObjectPass`` clears the
temporary and records the parameter index on the live object. The function
``clothRtObjectParameter`` claims the instance for that parameter's cleanup
slot.

The index prevents an earlier alias of the same handle from taking
ownership. If a call or conditional produced an alias or null, its empty
cleanup slot means there is nothing to transfer. This transfer uses the
existing handle ABI and requires no allocation.

The `ownership checker
<../../../Compiler/Frontend/src/semantic/ownership/ownership.co>`_ records
which class parameters are consumed. It checks direct calls after checking all
the bodies, including specializations. See the `parameter move tests
<../../../Compiler/Tests/Frontend/Driver/parameter-moves.test>`_ and
`temporary argument tests
<../../../Compiler/Tests/Frontend/Driver/temporary-parameters.test>`_.

For a field or element, the `member move
<../../../Compiler/Backend/src/lowering/objects/moves.co>`_ captures the
destination as it would for assignment. After evaluating a replacement
it resolves the saved indices against the current buffers.
``clothRtObjectMoveMember`` checks the owning address and transfers the
old instance to a temporary. Any replacement inherits the original parent
after a cycle check. Lowering writes the new value or clears the nullable
tag, then checks the container's invariants. See the `member move tests
<../../../Compiler/Tests/Frontend/Driver/member-moves.test>`_.

At the end of a statement, lowering walks the temporary entries in
reverse order. The runtime destroys an instance only if its binding
still matches the cleanup slot. A reference to a mutable class local
carries its cleanup slot so a fresh value can transfer to the caller.
See the
`temporary lifetime tests <../../../Compiler/Tests/Frontend/Driver/class-temporaries.test>`_.

Destruction and access checks
-----------------------------

The runtime validates the slot and generation before exposing the object's
data. For a direct method call, the backend captures the receiver and
applies the required checks before evaluating arguments and when accessing
the receiver. A field write retains its receiver while evaluating the source
expression.

An immediate read of a fixed matrix with local indices checks the owner when
it selects the field. During an indexed write, a subscript can destroy the
owner, so lowering checks it again before selecting the next cell. See the
`matrix owner check test
<../../../Compiler/Tests/Frontend/Driver/fixed-array-owner-checks.co>`_.

Cleanup marks the instance as being destroyed and invokes the concrete
destructor chain. A destructor can still access ``self`` directly. Cleanup
then releases owned fields in reverse declaration order, working from the
derived class through its bases. Finally, the runtime retires the handle and
releases native field storage. See the `runtime ABI
<../../../Compiler/Runtime/include/cloth/object.h>`_ and the `linked lifetime
tests <../../../Compiler/Tests/Frontend/Driver/class-lifetime.test>`_.

`Backend <index.rst>`__
