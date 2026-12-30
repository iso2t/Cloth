.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Numeric constraints and boxing
==============================

For each constrained local, the checker stores the converted endpoints,
upper-bound inclusion and guard location with the declaration in its
body context. This keeps the correct bounds for each generic instance.
A known out-of-range write produces ``C3144``. When a write still needs a
runtime check, lowering retrieves the bounds for the destination.
See the `recorded bounds
<../../../Compiler/Frontend/src/semantic/checked/constants.co>`_ and the
`constraint checker <../../../Compiler/Frontend/src/semantic/statements/constraints.co>`_.

For a `constrained declaration
<../../../Compiler/Backend/src/lowering/assignments/declarations.co>`_,
lowering checks the converted initializer before binding the local. On
reassignment, `store
<../../../Compiler/Backend/src/lowering/storage/stores.co>`_ checks the
converted result just before the write. A grouped write captures the
right-hand values once and checks each destination in write order.

A proven in-range write needs no membership guard. The guard materializes the
endpoints in the destination type and applies the same comparison used for
range membership. Integer comparisons use the type's signedness. Ordered
floating-point comparisons reject NaN. See the `constraint implementation
<../../../Compiler/Backend/src/lowering/storage/constraints.co>`_ and the
`guard placement and boundary tests
<../../../Compiler/Tests/Frontend/Driver/binding-constraints.test>`_.

Borrowing a constrained local
-----------------------------

A writable borrow of a constrained local carries a pointer to a private
constant range. The endpoints use the local's exact LLVM type. A null
range pointer designates unrestricted storage. ``storeValue`` uses the
same membership check for a reference assignment, dereference update,
or individual grouped destination. A write through a borrow also
invalidates the checker's numeric proof for any constrained local it
could have changed. See the `native borrow tests
<../../../Compiler/Tests/Frontend/Driver/constrained-borrows.test>`_.

Owning a box
------------

The local keeps its scalar representation. When a constrained local
converts to ``Number``, `numeric boxing
<../../../Compiler/Backend/src/lowering/numerics/number_box.co>`_ captures its current value and both
endpoints. ``cloth_rt_number_constrain_owned`` packages them with the state tag
and inclusion flag in an immutable snapshot. The ``Constrained`` state
method reads that payload. See the `state definition
<../../../Compiler/Stdlib/StandardLibrary/src/std/numeric.co>`_ and the
`numeric box implementation <../../../Compiler/Runtime/src/object.c>`_.

Each boxing operation that returns a box gives the caller one reference. The
box stores its reference count in its lookup entry. The table shares a live
box by type and bits without keeping it alive. A constrained snapshot
retains its value and each endpoint once, including when the handles
coincide. The last release unlinks the entry under the registry lock and
advances the slot generation before releasing the snapshot's dependencies.

The runtime reuses eight cells for values up to 128 bits and four for
constraints. Larger values and additional live boxes get individual backing
allocations. The `native box tests
<../../../Compiler/Tests/Frontend/Driver/number-boxes.test>`_ exercise slot
reuse, table growth, state queries and the last release of a shared box.

The `copy and disposal helpers
<../../../Compiler/Backend/src/lowering/ownership/buffers.co>`_ visit
``Number`` and ``Object`` handles in locals, fields and array cells.
An ``Object`` can carry the same box after a conversion from ``Number``.
The runtime ignores inline integers and class handles in these helpers.
Class ownership therefore still travels through the separate owner
slot. A conditional result preserves the selected box before cleaning
up its arm. Function arguments borrow their input and each return
transfers a reference to the caller.

`Backend <index.rst>`__
