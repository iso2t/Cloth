.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Aggregate ownership
===================

A class can own a child through a field or hold an alias to it. The field
layout is the same in either case. Each direct class or interface field,
including a nullable one, stores its value at offset zero followed by a
64-bit cleanup slot. Both live in the parent's allocation.

The registry tracks temporary instances so a field can take ownership of a
fresh constructor argument while a named argument stays with its owner. On
acquisition the registry records the parent handle and the field's cleanup
slot. Cycle checks follow parent handles through fields, aggregate members,
state payloads and owning lists. A visitor creates no parent link.

Lowering writes the new value first. The `field ownership update
<../../../Compiler/Backend/src/lowering/objects/fields.co>`_ registers
any new child before the old child's destructor runs. A reference or
pointer to a direct object field carries a distinct access mode so an
indirect store can find the cleanup slot.
Array elements and struct fields use the value address itself as the
binding. See the `field ownership tests
<../../../Compiler/Tests/Frontend/Driver/class-fields.test>`_.

Moving array and struct storage
-------------------------------

`OwnershipHelpers <../../../Compiler/Backend/src/program/ownership.co>`_
lets functions in the same module reuse buffer copy and disposal functions
and aggregate visitors. The `aggregate ownership pass
<../../../Compiler/Backend/src/lowering/ownership/aggregates.co>`_ emits a
function per aggregate layout to visit its class and interface handles. It
skips absent nullable payloads and follows the live cells of each array
descriptor.

Only the address registered for a handle can release it. Copying a struct or
array therefore copies the handle without giving the destination a second
owner. When the array runtime moves a range of cells, the registry updates
matching addresses in the opposite direction to the shift. A duplicate alias
cannot move the same owner twice.

When a move changes the addresses of owning cells, ``ClothPass`` records
each owned handle's position in the source walk. ``ClothClaim`` binds it to the
corresponding address in the destination. These walks agree even when
one side stores a fixed array inline and the other uses a descriptor.
``ClothLocate`` counts handles across nested literal inputs, skipping
absent nullable payloads. An alias before its owner therefore stays an
alias when the literal becomes part of a larger value.

Moving a growable array to a fresh local can skip both walks. Transferring
the descriptor leaves the cells at their registered addresses. If a saved
address needs the original storage, lowering copies the buffers and binds
the owners to the new cells.

Assigning a moved value or a complete function result can reuse its buffers.
The destination still collects its previous owners. For a move into a class
field, ``ClothReceive`` restores the owning positions and ``ClothInstall``
checks the new parent for cycles before displaced children run their
destructors. See the `move assignment tests
<../../../Compiler/Tests/Frontend/Driver/move-assignments.test>`_.

Passing storage to a function
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

An exact aggregate move into an internal function or a statically selected
class or struct method can use a ``.slots`` entry point. Aggregate parameters
receive pointers to stack slots. Other parameters keep their usual
representation. The caller can clean up each slot until dispatch. The callee
releases or forwards the buffers and clears their slots before returning.

Virtual calls, function values and exported calls use the ordinary value ABI.
They match each transferred handle by parameter index and position.
Constructors expose the matching parameter's owners as each field is
installed. See the `move tests
<../../../Compiler/Tests/Frontend/Driver/aggregate-moves.test>`_ and the
`buffer lifetime checks
<../../../Compiler/Tests/Frontend/Driver/value-ownership.test>`_.

Collections
-----------

The `standard collections
<../../../Compiler/Stdlib/StandardLibrary/src/std/collections.co>`_ use
the private ``collections.forward`` intrinsic to consume a value parameter
without requiring an owner from every caller. For a class, lowering
transfers only the parameter's matching cleanup slot to the temporary.
An empty slot leaves the result borrowed. Arrays and structs use the
aggregate move path. The list's index setter stages the replacement
until the second index check succeeds, then passes it to the setter
using the same parameter index as a method call. See the
`collection ownership tests
<../../../Compiler/Tests/Frontend/Driver/collection-owners.test>`_.

``OwningList.append`` saves a visitor and uses ``std::move`` on its value
parameter. This checks the exact cleanup slot before the `acquire
intrinsic <../../../Compiler/Backend/src/lowering/intrinsics/collections.co>`_
calls ``clothRtObjectAcquire`` to attach the instance to the list.
The array stores only the visitor.
``clothRtObjectRelease`` puts ownership in transit for the return from
``removeAt``. During ``clear``, the list detaches its array before invoking
destructors and rejects reentrant mutation. See the `owning list tests
<../../../Compiler/Tests/Frontend/Driver/owning-list.test>`_.

Before a replacement, the runtime links the displaced owners by registry
index using a stack slot for the head. After the write it binds fresh
instances and reclaims any previous owners present in the new value.
Only then does it destroy the remaining children, outside the registry
lock. A transfer by a destructor unlinks the affected child. See the `aggregate ownership tests
<../../../Compiler/Tests/Frontend/Driver/aggregate-owners.test>`_.

Returning an owner
------------------

Consider ``return items, std::move(items);``. Both results contain the same
handles, but only the second owns the items. The compiler must preserve that
distinction even if the caller discards one result.

On a return path, lowering moves matching owners into result slots before
cleaning up the remaining locals. It makes those instances available to the
caller only after destructors finish. A destructor can therefore call a
helper that returns an alias without taking ownership of the pending result.

For aggregates the compiler visits eligible owner slots in the scopes being
exited. It protects matching handles in the result until cleanup finishes,
including handles reached through aliases. For multiple results,
``ClothReserve`` records which result produced an owner. ``ClothSelect``
makes that owner available when its destination is ready. A discarded owner
stays on the temporary cleanup stack.

Conditional arms transfer only owners created inside the arm. A borrowed
result carries the same handle and leaves its owner unchanged. See the `class
scope tests <../../../Compiler/Tests/Frontend/Driver/class-owners.test>`_.

Variant matches
---------------

The object and buffer visitors `dispatch on the active tag
<../../../Compiler/Backend/src/lowering/variants/visits.co>`__ before
walking a record. A cleared slot has no children. When named arguments
reorder owned fields, construction keeps their owners separate until it
can record their positions in field order.

`Match lowering <../../../Compiler/Backend/src/lowering/variants/matches.co>`__
evaluates the subject once into a cleanup slot. A tag test precedes
each payload read, including nested cases. The first pass branches
to the next arm on any failed presence, case or literal test.
Guard bindings end before control passes to either
the selected body or the next test. On the selected edge, only owners
bound to the captured fields can transfer to the arm. Discards remain
with the capture. The usual result and jump cleanup paths then protect
returned owners and dispose of the rest. The `ownership tests
<../../../Compiler/Tests/Frontend/Driver/variants-ownership.co>`__ check
the order of those operations with observable destructors.

`Backend <index.rst>`__
