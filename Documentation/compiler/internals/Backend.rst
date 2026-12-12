.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Lowering a checked program
==========================

For a program whose ``main`` calls an imported ``identity``, one object
contains both functions. ``main`` has external linkage and the helper has
internal linkage. The `program lowering queue
<../../../Backend/src/backend/program_lowering.cpp>`_ follows selected calls from the checked
entry point. Declaring each LLVM function before lowering its body lets
recursive calls use the same declaration. See the `object-file example
<../driver/Objects.rst#functions-in-another-file>`_.

Each `function body <../../../Backend/src/backend/lowering/function.cpp>`_
borrows the module's LLVM builder and tracks its own locals, loop targets,
and array lifetimes.

Separate compilation
--------------------

The frontend records the logical names of library entry units in
``CheckedProgram::nativeModules``. An exported function is identified
by its declaring unit, its checked signature and its public visibility.
A named library seeds the lowering queue with its concrete public
top-level functions and their default argument thunks. Private helpers
and ordinary source imports enter the queue when reached. A call to
another native library creates an external LLVM declaration. Generic
instances continue to use the requesting object's specialization cache.

The ``cloth_v1`` link name encodes the normalized module and function
names as UTF-8 hex components. Parameter and result types
record the checked base name, integer or floating width and nullability.
For a struct result the link name also records the concrete type arguments,
the target size and alignment, and each field's normalized name, type and
byte offset in declaration order. The same encoding appears in the object's
native interface record, so Shuttle can detect a field swap even when the
total size and alignment stay the same.
A default thunk adds its parameter index. This makes the same overload
addressable after source relocation, declaration reordering or a
parameter rename. Changes
to that signature or to the calling convention require rebuilding
consumers. ABI changes to encoding or value representation require a new
version of the link name. The `separate-compilation regression
<../../../Tests/Compiler/Driver/native-library.test>`_ checks symbol
bindings and relinks an existing consumer object with a changed provider.

Types and the target
--------------------

``LoweredModule`` creates an LLVM target machine using the toolchain's
triple. On x86 the requested width selects the architecture while retaining
the platform and ABI. Before lowering the entry point, the backend sets
the module's triple and data layout and checks LLVM's pointer width and
integer allocation and alignment against the checked ``TargetLayout``.
Target-dependent widths such as ``usize`` must agree at both ends of the
`frontend handoff <Frontend.rst#the-checked-program>`_.

``ValueTypes`` selects the representation for each use. Internal direct
calls pass local value representations. A fixed-size array travels as a
snapshot of its cells. Struct fields in storage follow the offsets in
``CheckedProgram::structLayouts``.
A nullable scalar carries its presence information so a present zero
survives storage and a call. A fixed-size array local stores its elements
at the checked stride. See `LLVM value types
<../../../Backend/src/backend/value_types.cpp>`_, `integer layout
<../storage/Integers.rst>`_, and `aggregate layout <../storage/Aggregates.rst>`_.

A string value holds a data pointer, a target-sized UTF-8 byte length,
and a storage owner. A literal's bytes live in a private constant global
and its owner is null. For a checked ``ProviderKind::StringSize``, lowering
counts UTF-8 leading bytes up to the stored length, so an embedded zero
counts as a character. See `string lowering
<../../../Backend/src/backend/string_value.cpp>`_ and its `linked tests
<../../../Tests/Compiler/Driver/string-size.test>`_.

A fixed array field has two LLVM representations. An SSA struct value
holds the cells inline. A mutable struct slot uses the checked field
offsets and a descriptor pointing to a buffer allocated for that slot.
``ValueTypes::loadLocal`` takes a value snapshot and ``storeLocal`` writes
the cells into the destination's buffer. Whole-struct assignment therefore
preserves a cell address already captured for an indexed write or a
scalar borrow from a local struct. See
`aggregate loads and stores <../../../Backend/src/backend/aggregate_storage.cpp>`_,
`array storage <../storage/Aggregates.rst#array-storage>`_, and the
`linked field tests <../../../Tests/Compiler/Driver/fixed-array-fields.test>`_.

A nullable fixed-size array field has a presence byte for its current
value and a separate shape witness in the enclosing struct. Clearing
the field preserves the last known dimensions. Whole-struct copies
carry that history along with the current fields. A presence proof
lets an indexed write address the destination's backing buffer directly.
See `array storage <../storage/Aggregates.rst#array-storage>`_ for the
placement of the witness and the distinction between an absent field
and a present array with an empty dimension.

``ValueTypes::slotType`` describes a fixed array's addressable buffer.
The backend checks its size and alignment against
``CheckedProgram::arrayDataLayout``. A struct element occupies its checked
stride there, including its array field descriptors. In the SSA value
returned by ``localType``, that same element holds the field cells inline.
When the representations differ, ``copyBuffer`` traverses the dimensions
with counted loops and loads or stores each element's fields. A zero
extent skips the element traversal. At initialization, ``allocateBacking``
allocates a buffer for each nested array field and uses the surrounding
indices to give each struct element its own cells. See the `buffer copy
implementation <../../../Backend/src/backend/array_storage.cpp>`_ and
`array of structs tests <../../../Tests/Compiler/Driver/array-of-structs.test>`_.

For ``rows[r][c]``, lowering checks ``r`` against the row count before
evaluating ``c`` and checking it against the column count. A read from an
immutable local can address the element directly. If a subscript can
reassign a mutable local, lowering captures the receiver's value before
evaluating that subscript. The `rectangular array driver test
<../../../Tests/Compiler/Driver/rectangular-array.test>`_ exercises both
evaluation order and bounds failures.

For a nullable fixed-size array, both the physical slot and the SSA
value wrap their respective buffers with ``nullable::type``. Whole-local
assignment copies the presence byte and the cells. When the frontend
proves the local present, ``tryArrayAddress`` uses ``nullable::payloadAddress`` to locate
the buffer for an indexed read or write. Array iteration and structural
comparison of present arrays use the same projection when borrowing a
slot. The `nullable array driver test
<../../../Tests/Compiler/Driver/nullable-fixed-array.test>`_ covers
copying, clearing the source during iteration, and indexed side effects.

When the element is a nullable fixed-size row, the addressable element
contains a tagged descriptor. Its SSA value contains a tag and inline
cells. Indexed reads and writes use ``arrayElementPlace`` to select the
descriptor. Loading the row captures its cells, and storing it copies them
into the selected destination row's backing buffer. For the slot stride
and fixed shape table, see `array storage
<../storage/Aggregates.rst#array-storage>`_.

For a built-in write such as ``cells[i] = value`` on a fixed-size array,
the statement dispatcher calls ``lowerElementAssignment``. ``tryArrayAddress``
selects the buffer and its owner. ``fixedElementAddress`` checks the
subscript and projects the cell address. A compound update reads that cell
before evaluating the right-hand side. A fixed-size local keeps its
address across reassignment. For a fixed-size field inside a growable
array element, the selection carries a reload operation. Before the
store, it uses the saved indices to find the cell in the current buffer
and checks that the growable element still exists. See `address selection
<../../../Backend/src/backend/lowering/storage_access.cpp>`_, `assignment lowering
<../../../Backend/src/backend/lowering/assignments.cpp>`_, the `buffer replacement test
<../../../Tests/Compiler/Driver/growable-struct-cells.test>`_, and the `nested assignment test
<../../../Tests/Compiler/Driver/rectangular-array-write.test>`_.

Numeric binding constraints
---------------------------

For each constrained local, ``BodyFacts::bindingConstraints`` maps its
declaration token to the converted endpoints, upper-bound inclusion, and
option span. The numeric type comes from ``localTypes`` in the same
checked body, including for a concrete generic instance. A known
out-of-range write produces ``C3144``. For a write that still needs a
runtime check, ``constraintChecks`` maps the individual destination token
back to its declaration. See the `checked facts
<../../../Compiler/include/semantic/checked_program.hpp>`_ and the
`binding checker <../../../Compiler/src/semantic/bindings.cpp>`_.

``FunctionLowering::guardBindingConstraint`` uses those facts after
converting the initializer and before binding the local. On reassignment
it checks the converted result just before the store. A grouped write
captures the right-hand values once and checks each destination in write
order. A proven in-range write needs no membership guard. The guard
materializes the endpoints in the destination type and calls
``rangeContains``, the same comparison used for range membership.
Integer comparisons use the type's signedness. Ordered floating-point
comparisons reject NaN. See the `constraint implementation
<../../../Backend/src/backend/lowering/assignments.cpp>`_ and the
`guard placement and boundary tests <../../../Tests/Compiler/Driver/binding-constraints.test>`_.

A writable borrow of a constrained local carries a pointer to a private
constant range. The endpoints use the local's exact LLVM type. A null
range pointer designates unrestricted storage. ``storeValue`` uses the
same membership check for a reference assignment, dereference update,
or individual grouped destination. A write through a borrow also
invalidates the checker's numeric proof for any constrained local it
could have changed. See the `native borrow tests
<../../../Tests/Compiler/Driver/constrained-borrows.test>`_.

The local keeps its scalar representation. When a constrained local
converts to ``Number``, ``convertValue`` boxes its current value and both
endpoints. ``cloth_rt_number_constrain`` packages them with the state tag
and inclusion flag in an immutable snapshot. The ``Constrained`` state
method reads that payload. See the `state definition
<../../../Stdlib/StandardLibrary/src/std/numeric.co>`_ and the
`numeric box implementation <../../../Runtime/src/object.c>`_.

.. _growable-integer-locals:
.. _growable-scalar-locals:

Growable array locals
---------------------

The checked ``ArrayMutation`` selects the runtime call for a growable
local. Lowering evaluates the receiver and each argument in source order.
``insert`` passes the captured value in a typed slot. ``removeAt`` supplies
an output slot of the element's LLVM type and loads it after the call.
Both pass a target-sized index and the checked cell stride and alignment.
The runtime checks the index against the current descriptor length, which
also supplies ``::size``. See the `linked mutation tests
<../../../Tests/Compiler/Driver/growable-array-mutations.test>`_.

Copying to fixed-size storage also checks the current length against the
destination extent. See the `runtime call builders
<../../../Backend/src/backend/growable_array.cpp>`_ and `growable buffer
layout <../storage/Aggregates.rst#growable-array-buffers>`_.

For rectangular arrays with an open dimension and non-nullable rows,
the runtime copies and releases each row descriptor recursively. When a
fully fixed array crosses into growable storage, lowering copies its inline
cells into the row buffers. A nested write captures each checked index
in source order. After the right-hand side runs, it resolves those
coordinates against the current buffers before storing. The `rectangular
growable array test <../../../Tests/Compiler/Driver/growable-rectangular-array.test>`_
checks copy independence, shape and bounds errors, and allocation balance.

Indexing, removal, and iteration take the cell type from
``ValueTypes::localType``. A nullable cell carries its presence byte
through these operations. An indexed read extracts the payload when
the frontend has proved presence. Before issuing a buffer operation,
``arrayCellLayout`` checks LLVM's allocation size and alignment against
``CheckedProgram::storageLayout``. See the `nullable cell tests
<../../../Tests/Compiler/Driver/growable-nullable-cells.test>`_.

An indexed read captures a mutable array before an index expression can
replace it. An indexed write saves its coordinate and checks bounds
before the right-hand side. A compound update also saves the old cell
value. The store uses the current descriptor and length because either
can change while evaluating the right-hand side.

``ArrayLifetimes`` tracks local owners and temporary snapshots in
zero-initialized entry-block slots. Temporaries are released after the
statement consumes them. Exiting a block releases its locals, including
when a ``break``, ``continue``, or ``return`` crosses that block.
The `lifetime test <../../../Tests/Compiler/Driver/Inputs/growable-array-lifetime.co>`_
checks the live allocation count at scope boundaries. See `lifetime lowering
<../../../Backend/src/backend/array_lifetimes.cpp>`_ and the `linked driver test
<../../../Tests/Compiler/Driver/growable-array.test>`_.

Class reference storage
-----------------------

Class and interface values use an LLVM 64-bit integer on both targets. An array copy
therefore retains each instance's identity while its destination gets
independent cells. Raw ``===`` compares handles and accounts for nullable
operands. Array equality consults the checked element operator selection.

Construction evaluates the checked arguments and defaults, allocates one
instance, and passes its handle as a hidden parameter through constructor
delegation. The concrete base occupies the prefix of the instance's
storage. Each class's remaining fields follow their checked
``classFieldIndex`` order. Lowering checks the combined field sizes and
alignment padding against the target's addressable size before emitting
the allocation. Fixed array backing storage inside a stored
aggregate belongs to the instance. Growable fields own their buffers.
See `class layout and callbacks <../../../Backend/src/backend/class_objects.cpp>`_.

The runtime validates the slot and generation before exposing its data.
For a direct method call, the backend captures the receiver and applies
the checked ``beforeArguments`` and ``atAccess`` facts around argument
evaluation. A field write retains its receiver through evaluation of
the source expression. Deletion marks the instance as being destroyed,
invokes the concrete destructor chain, releases native field storage,
and retires the handle. Direct destructor access to ``self`` is permitted
during that chain. An immediate read of a fixed matrix with local indices
checks the owner when it selects the field. During an indexed write,
a subscript can delete the owner, so lowering rechecks it before selecting
the next cell. See the `runtime ABI <../../../Runtime/include/cloth/object.h>`_,
the `linked lifetime tests <../../../Tests/Compiler/Driver/class-lifetime.test>`_,
and the `matrix owner check test <../../../Tests/Compiler/Driver/fixed-array-owner-checks.co>`_.

Method and state dispatch
-------------------------

The checked call records a static receiver, a contract, any concrete
method type arguments, and any state qualifier. Lowering assigns that
combination a slot. As
reachable bodies allocate classes or introduce more slots, the backend
resolves each new class/slot pair against the frontend's ``TypeDispatch``.
It visits concrete classes in order of first allocation during lowering
and each class's states in name order. The selected implementations enter
the body queue in that order. Once the queue is empty, the backend emits
the constant tables in the same order. The call evaluates arguments and
defaults using its static contract before looking up the implementation
on the captured handle. See the `dispatch emitter <../../../Backend/src/backend/dispatch.cpp>`_.

Each object records its concrete descriptor and an activation for each
active state. A state row contains the callable slots provided by that
state. The runtime scans active rows for a unique implementation. A
qualified slot has entries only for its named state. A separate state
definition attached to two hosts can require two bodies, each using its
host's checked attachment facts. Re-entry replaces one state's payload,
leaving releases it, and deleting the object releases every remaining
payload. A running method holds a snapshot of the payload it received.
See the
`object runtime <../../../Runtime/src/object.c>`_.

Reference comparisons through a base class or interface use the checked
equality candidates for the concrete receiver and test the peer's nominal
type before calling a body. The frontend orders candidates with the same
specificity rule it uses for a direct operator and records competing peer
types. A match against a competing type reports an ambiguous overload.
Structural array comparisons use the selected
element operator, preserve operand order, and stop on the first mismatch.
For a checked indexed write, lowering captures the receiver and index once
and invokes the selected validator before the read and before the store.
A dedicated update on a class element needs only the captured handle after
the getter. See the `linked operator tests <../../../Tests/Compiler/Driver/operator-dispatch.test>`_.

Direct calls and results
------------------------

``ModuleFunctions`` caches each LLVM declaration before queuing its body.
The key contains the declaration, the frontend's canonical closed
``InstanceKey`` when specialized, and the parameter index for a default.
Recursive calls and calls from other modules reuse the declaration.
A different concrete receiver, type argument, or operator selector can
require another body. Only reachable instances enter the emission queue.

Each closed callable uses its ``GenericInstance`` signature and body facts
for names, expressions, control flow, and nested calls. The enclosing
type instance supplies field types, base types, and primary constructor
initializer facts. Constructor guarantees store a separate checked
signature on the enclosing instance so their defaults can reference
the guarantee's own parameters. See the `frontend specialization records
<../../../Compiler/include/semantic/checked_program.hpp>`_.

``argumentContract`` identifies the declaration
that owns the defaults. Lowering evaluates the supplied expressions in
source order and places their values using ``parameterForArgument``.
It then visits ``omittedParameters`` in order. Each default is an internal
function receiving the preceding parameter values. Its body uses the
declaring scope, and recursive calls reuse the same LLVM declaration.
See `call lowering <../../../Backend/src/backend/lowering/calls.cpp>`_ and
the `function ABI implementation <../../../Backend/src/backend/function_abi.cpp>`_.

A direct struct method receives the physical address of its receiver,
an owner, and an access mode. A mutable place lends its address for the
call. A value expression supplies a temporary copy. For a growable array
cell, each indexed buffer contributes a caller-local record with its
generation and its parent owner. Validating the receiver checks these
generations and the enclosing object, including its destructor-access
permission. The checks also apply when a method forwards its receiver or
passes a field by reference. Defaults and directly selected operators use
the same receiver ABI. See the `linked specialization
and borrowed-receiver tests <../../../Tests/Compiler/Driver/generic-specialization.test>`_.

Cloth pointers and reference parameters occupy one target word. Standalone
programs use raw addresses when their borrows need no runtime checks.
Otherwise the word points to a function-local record containing the slot
address. Programs that borrow object fields also carry the owner handle
and permission to access a field during destruction. Growable array
element borrows carry the buffer's integer address and borrow generation.
The runtime retires that generation when a structural change invalidates
the cells. Checking
the recorded pair before access also detects reuse of the same allocation
address. A fixed-size local array keeps its cells in place. A borrow site
outside repeated control flow needs one record in the function's entry
block, even when both indices in ``rows[i].cells[j]`` are computed.
When a loop can revisit the site with different indices, the local slot,
field declarations, and literal indices identify a record table.
Address selection returns the bounds-checked indices in outer-to-inner
order. Borrow lowering uses them to select the record for each captured cell,
so pointers saved on earlier iterations still reach their original cells.
See `borrow record construction <../../../Backend/src/backend/lowering/storage_borrows.cpp>`_,
the `single-record IR test <../../../Tests/Compiler/Driver/fixed-array-borrow-record.co>`_,
and the `fixed-array borrow test <../../../Tests/Compiler/Driver/fixed-array-borrows.test>`_.

A named native library and its consumers always use the full
record, including the pointer to a numeric binding's range. Returning
or forwarding a caller's pointer passes the original record. Its storage
lives in the frame that captured the address. See the `storage borrow test
<../../../Tests/Compiler/Driver/storage-references.test>`_.

Zero results use LLVM ``void``, one uses its value type, and several use
an LLVM struct in declaration order. A grouped write captures the source
values before changing any destination. Growable results transfer
independent buffers to the caller, which registers each for cleanup.
For a deferred read, lowering uses the checked block and result index.
Each return in that block branches to the read's continuation after
preserving the results and releasing block-local owners. The enclosing
function's locals remain available on the next read. See the
`linked call and result tests <../../../Tests/Compiler/Driver/call-results.test>`_.

The external C ``main`` adapts host arguments and exit status when the
Cloth signature requires it. Calls from Cloth use the original
signature. The runtime keeps argument bytes alive until the entry
returns, including after a Cloth array copy or resize. See the
`argument runtime <../../../Runtime/src/arguments.c>`_ and
`process status cases <../../../Tests/Compiler/Driver/entry-arguments.test>`_.

Control flow and effects
------------------------

Use the selected call and parameter bindings when lowering a call.
Evaluate explicit arguments in written order. When an operand transfers
control, preserve earlier effects and skip later operands and the operation
itself. For example, a ``return`` inside a call argument can finish the
caller before the callee is entered. At a branch join, give an LLVM phi
node an incoming value only from a block that actually reaches the join.
See `expression dispatch <../../../Backend/src/backend/lowering/expressions.cpp>`_
and `control-flow lowering <../../../Backend/src/backend/lowering/control_flow.cpp>`_.

``lowerGuardedAccess`` evaluates the receiver once. When the checked
type is nullable, its presence byte branches around the continuation.
On the present edge, the ``GuardedReceiver`` node refers to the captured
payload, so a nested field read uses the ordinary checked struct layout.
A frontend presence proof supplies that payload directly. A plain field
result becomes present, and an already nullable field keeps its own tag.
The absent edge supplies a null result to the join. The `guarded field
test <../../../Tests/Compiler/Driver/guarded-struct-field.test>`_ covers
nested guards, fallback side effects, and a receiver that returns early.

For a built-in ``RangeOperation::Construct``, lower both endpoints in
source order at the checked numeric width. Floating-point construction
checks both endpoints for infinity and NaN before producing the range.
The `standard range struct <../../../Stdlib/StandardLibrary/src/std/range.co>`_
supplies the storage layout. Its fields hold the start, the end, and a
one-byte inclusion flag in that order. An immutable local holds this
aggregate in SSA. A value-producing ``if`` selects the whole
aggregate so the endpoints and flag come from the same arm. See the
`range representation <../../../Backend/src/backend/range_value.cpp>`_ and
`checked storage layout <../../../Compiler/src/semantic/storage_layout.cpp>`_.

Locals and struct fields use the same range type from
``ValueTypes::get``. For ``Range<T>?``, the standard nullable layout puts a
presence byte before the aligned range payload. Comparisons with ``null``
read that byte. The inclusion flag stays inside the payload, so even
the all-zero payload of ``0..0`` can be present. When the frontend
proves a local or field present, ``readValue`` projects that payload for
membership or iteration. The `nullable range driver test
<../../../Tests/Compiler/Driver/nullable-integer-range.test>`_ covers fallback
evaluation. The `struct range field test
<../../../Tests/Compiler/Driver/struct-range-fields.test>`_ checks that clearing
a field preserves the range in a previously copied struct.

The frontend records ``RangeOperation::Membership`` for a built-in
membership test. For ``is`` with a named value target, ``BodyFacts::valueTests``
holds the resolved binary expression. Lower its operands in source order,
including when equality places the range first. Compare the member with
the start and end using the checked integer signedness or ordered
floating-point comparisons. The inclusion flag selects the upper-bound
test. ``!=`` negates the membership predicate before it becomes a Cloth
boolean. The `integer membership test
<../../../Tests/Compiler/Driver/integer-range-membership.test>`_ and
`floating-point membership test
<../../../Tests/Compiler/Driver/float-range-membership.test>`_ cover
endpoint effects, early returns, and both operand orders.

The frontend keeps the nullable range type when checking a conditional
operand, so a literal range and a ``null`` branch share the peer's type.
When it selects ``RangeOperation::Equal``, evaluate the left range before
the right. ``RangeValue::equal`` compares each pair of
integer endpoints at its checked width and the inclusion flags as LLVM
predicates. For a comparison with a nullable operand, lift a plain range
to a present value. ``nullable::equal`` selects the structural result
when both operands are present and compares presence otherwise. This
keeps an unused payload out of the result. Negate the resulting predicate
for ``!=``, then convert it to a Cloth boolean. The `range equality
driver test <../../../Tests/Compiler/Driver/integer-range-equality.test>`_
and the `nullable range equality driver test
<../../../Tests/Compiler/Driver/nullable-integer-range-equality.test>`_
check presence, individual field differences, operand effects, and early
returns.

For built-in array equality, the frontend checks rank and cell type.
``tryLowerArrayEquality`` compares nested LLVM buffer types when both
shapes are fixed. It evaluates both operands once in source order.
When a computed right operand can reassign a mutable left local, lowering
captures the left presence and any cells the comparison needs.

For a growable operand, ``lowerArrayBuffer`` reads the
descriptor's logical length. A fixed-size peer supplies its declared
length. ``equalArrayBuffers`` enters the cell loop only for two present
arrays with equal, nonzero lengths. It loads each cell at its checked
type. Scalar comparison uses the full integer width, the boolean truth
value, the Unicode scalar value, or ordered floating-point equality.
Even a comparison of a buffer with itself visits the cells because a
NaN compares unequal to itself. The `growable scalar tests
<../../../Tests/Compiler/Driver/growable-scalar-arrays.test>`_ exercise
signed zero and NaN at all three floating-point widths.
The `linked traversal tests
<../../../Tests/Compiler/Driver/growable-array-traversal.test>`_
exercise mixed storage, empty buffers, and operand evaluation order.

For different shapes, equality holds only when both arrays are absent.
For matching empty shapes, the presence flags determine equality. Both
cases skip the cell loop. For matching nonempty shapes, a branch admits
only two present arrays to the loop. Its other edge returns the equality
of the flags, so an absent payload cannot affect control flow. The
`nullable comparison test
<../../../Tests/Compiler/Driver/nullable-fixed-array-equality.test>`_
exercises these paths and operand side effects.

Contiguous rows that are always present share a flat cell buffer.
Dividing its allocation size by the cell's stride gives the cell count, including
for padded integer types. A single target-sized index visits the cells in
row order and stops at the first unequal pair. The loop uses scalar
equality or ``RangeValue::equalPacked``, preserving the cell type's
rules for NaN, null, and range end inclusion. See the `rectangular
comparison test <../../../Tests/Compiler/Driver/rectangular-array-equality.test>`_
and the `range array test <../../../Tests/Compiler/Driver/fixed-array-range-equality.test>`_.

``FunctionLowering::equalArrayBuffers`` walks contiguous dimensions in one
loop up to the next nullable row. Two absent rows compare equal.
A difference in presence ends the comparison. When both rows are
present, it recurses into their elements. An empty row still
has a presence tag to compare. The `nullable row driver test
<../../../Tests/Compiler/Driver/nullable-array-rows.test>`_ covers nested
row tags, equality after clearing or replacing a row, and a right
operand that reassigns the left array.

``FunctionLowering::lowerFor`` takes the counter type from
``BodyFacts::iterations``. A range written in the header supplies its
bounds directly. For a stored range, the loop extracts the bounds once
on entry. Both paths feed the same counter phi. The end test uses the
inclusion flag, with signed or unsigned comparisons for integers and
ordered comparisons for floats. The
`stored range test <../../../Tests/Compiler/Driver/stored-integer-range-loop.test>`_
exercises repeated traversal and conditional bounds.

A range loop's ``continue`` goes to its step. For ``n = expression``, save
the counter the body left behind before evaluating the expression, which
can itself write to ``n``. The no-progress guard fires if the replacement
equals that saved value and would start another iteration. Use the block
after the guards as the predecessor for the phi node's next value. A step
that returns from the function contributes no back edge. The
`assignment driver test <../../../Tests/Compiler/Driver/assignment-integer-range-loop.test>`_
exercises the side effects, and the `lowering tests
<../../../Tests/Backend/Unit/control_flow_lowering_test.cpp>`_ check the phi input.

Floating-point loops compare the rounded next counter with the saved
counter for every step, including the default increment. On 32-bit x86,
scalar arithmetic stores and reloads its result at the computation width
so the next operation sees the rounded value. Half arithmetic uses a
single-precision intermediate before conversion to half. If an x87 sum,
difference, product, or quotient lands halfway between two binary64
values, lowering rechecks the operation toward the other neighbor and
restores the caller's rounding mode before narrowing. This distinguishes
an exact tie from a value that first rounded to the midpoint in x87.
See the `arithmetic rounding test
<../../../Tests/Compiler/Driver/float-arithmetic-rounding.co>`_. The loop
also rounds its bounds and step amount before comparing them. The
`floating-point loop test <../../../Tests/Compiler/Driver/float-range-loop.co>`_
covers all three widths.

For ``IterationKind::Array``, ``lowerFor`` captures the source with
``lowerArrayBuffer`` before entering the body. A mutable source needs a
copy because the body can change a row that the loop has yet to visit.
The target-sized index advances along the outer dimension. With inline
rows, each load yields a whole row, even when the row contains zero cells.
For a growable source, the entry branch skips an empty buffer
and the back edge uses the captured length. A mutable source supplies
an owned snapshot for the lifetime of the loop. A read-only local can
lend its buffer directly.
``bindLocal`` copies that value into a writable slot allocated once in the
function's entry block. Each visit initializes the slot from the captured
array. ``continue`` advances the index and ``break`` exits the loop.
The `array iteration driver test
<../../../Tests/Compiler/Driver/fixed-array-iteration.test>`_ checks row
mutation, empty dimensions, and nested traversal.

Standard library calls and stored values
----------------------------------------

A collection loop consumes the frontend's ``Iteration`` record. Lowering
calls its selected ``foreach`` operator once and projects the checked slots
and element fields. A returned snapshot owns its growable buffers through
the loop exit. Assigning a struct or fixed array containing those buffers
copies the buffers before releasing the destination. Class disposal,
temporary cleanup and return-value transfers use the same per-type
operations. See `buffer ownership <../../../Backend/src/backend/buffer_ownership.cpp>`_.

``BuiltinCall`` supplies the primitive operation and its adapted arguments.
``ProviderSelection`` and ``BodyFacts::textConversions`` supply formatters
for explicit conversions, printing, and interpolation. A type information
value points to a module constant with its spelling, element descriptor,
rank, extent, width and predicates. See `built-in lowering
<../../../Backend/src/backend/builtin_lowering.cpp>`_ and `type metadata
<../../../Backend/src/backend/type_metadata.cpp>`_.

The text runtime allocates immutable UTF-8 bytes with a reference-counted
owner. A copy or nonempty substring retains that owner. Replacing a
stored string or leaving its scope releases its reference. A call borrows
its arguments and transfers ownership of each string result to its caller.
Arrays and aggregate fields use the same copy and disposal operations.
The last release frees the allocation. The `streaming input test
<../../../Tests/Compiler/Driver/string-lifetime.co>`_ keeps a substring
from the first line while discarding thousands of subsequent lines.

During a native Cloth call, ``charAt`` remembers the next scalar index and
byte offset for the most recently indexed string view on each thread.
The cursor retains the indexed view's owner. Reading consecutive indices in that view decodes each scalar once.
``substring`` can resume at that offset when locating its start, then scans
from there to its end. A backward lookup or a different view starts at
byte zero. The outermost Cloth call clears the cursor when it returns,
so a native caller can reuse borrowed storage. See the
`linked traversal test <../../../Tests/Compiler/Driver/char-at-traversal.co>`_.

The `Cloth string methods <../../../Stdlib/StandardLibrary/src/std/primitive.co>`_
implement trimming and replacement. Trimming finds the scalar bounds of a
view. Replacement chooses non-overlapping matches and encodes the resulting
scalars as UTF-8.

The ``DeclarationInfo::intrinsic`` selection identifies a registered file
or decoder operation. A file handle belongs to its object registry slot.
The lowering maps runtime status codes to the checked enum cases by name,
so the library can reorder its cases. See the `file runtime
<../../../Runtime/src/files.c>`_ and the `linked consumers
<../../../Tests/Compiler/Driver/stdlib-native.test>`_.

Runtime calls and object output
-------------------------------

A numeric method receives the primitive value at its declared width. The
checked receiver determines the signedness of integer operations and the
floating-point format in the specialized body. Numeric library intrinsics
lower to bit counting, radix conversion, floating-point absolute value,
floating-point formatting, and runtime error reporting. Printing calls the
selected formatter inside the imported Cloth console function. Its write
intrinsic passes a string descriptor to ``cloth_rt_text_write_v2`` for standard
output or ``cloth_rt_text_write_error_v2`` for standard error. An integer division
with a variable divisor needs a failure path for zero. The runtime writes
the diagnostic and terminates the process. The `runtime dependencies
<../driver/Objects.rst#runtime-dependencies>`_ identify the C source a
caller needs when linking each operation.

For ``std::exit(code, reason)``, the caller evaluates both arguments in
source order. For either exit overload, lowering embeds the file name,
source line and byte span of the caller's ``exit`` token in the object file.
A constant zero status skips this step. For a nonzero 32-bit status,
the process runtime sends the excerpt to the same
`Diagnostics renderer <../../../Diagnostics/src/cde/render.c>`_ used by the compiler.
The two-argument intrinsic passes the converted 32-bit status,
data pointer and target-sized byte length to ``cloth_rt_exit_message``.
A null reason supplies a zero-length span. The
`process runtime <../../../Runtime/src/process.c>`_ writes exactly that
span, including embedded zeros. Both exit helpers are non-returning.
The `linked exit tests <../../../Tests/Compiler/Driver/process-exit.test>`_
check observable argument effects, output bytes and process status.

The `output module <../../../Backend/src/backend/lowered_module.cpp>`_ verifies the LLVM
module before emission. For ``--emit llvm-ir`` it prints that module as text.
For object and assembly output it invokes the target machine. The `driver's writer
<../../../Compiler/src/file/output_file.cpp>`_ checks that the requested
destination cannot overwrite an input source. It writes and closes an
exclusively created temporary file in the destination directory before
renaming it over the output. A failed check or write preserves a previous
output file. The `driver test <../../../Tests/Compiler/Driver/emit.test>`_
checks output names and assembles and runs the emitted code. The
`IR test <../../../Tests/Compiler/Driver/emit-llvm-ir.test>`_ assembles both
target widths with ``llvm-as`` and checks their triples. The
`target tests <../../../Tests/Compiler/Driver/emit-object-targets.test>`_
inspect the object format, and the `failure tests
<../../../Tests/Compiler/Driver/emit-object-errors.test>`_ check diagnostics
and existing output files.
