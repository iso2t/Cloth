.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Growable array storage
======================

For a call such as ``rows.insert(i, row)``, the checker selects the mutation
and the backend emits the corresponding runtime call. `Array mutation
lowering <../../../Compiler/Backend/src/lowering/arrays/mutations.co>`_
evaluates the receiver and arguments in source order. If an argument moves
the buffer, lowering uses the saved destination to refresh the address.

The ``insert`` operation passes the captured value in a typed slot. The
``removeAt`` operation supplies an output slot of the element's LLVM type and
loads it after the call. Both pass a target-sized index and the checked cell
stride and alignment. The runtime checks the index against the current
descriptor length, which also supplies ``::size``. See the `linked mutation
tests
<../../../Compiler/Tests/Frontend/Driver/growable-array-mutations.test>`_.

`ArrayLayouts <../../../Compiler/Backend/src/program/arrays.co>`_ shares
cell callbacks, row descriptors and fixed bounds across function bodies.
Copying to fixed-size storage also checks the current length against the
destination extent. See the `runtime call builders
<../../../Compiler/Backend/src/lowering/arrays/storage.co>`_ and `growable buffer
layout <../../compiler/storage/Aggregates.rst#growable-array-buffers>`_.

Rectangular buffers
-------------------

For rectangular arrays with an open dimension and non-nullable rows,
the runtime copies and releases each row descriptor recursively. When a
fully fixed array crosses into growable storage, lowering copies its inline
cells into the row buffers. A nested write captures each checked index
in source order. After the right-hand side runs, it resolves those
coordinates against the current buffers before storing. The `rectangular
growable array test <../../../Compiler/Tests/Frontend/Driver/growable-rectangular-array.test>`_
checks copy independence, shape and bounds errors, and allocation balance.

An embedded row can reserve capacity while keeping its shape.
`reserveRow <../../../Compiler/Backend/src/lowering/arrays/rectangular.co>`_
evaluates the capacity first, then uses the saved indices to locate the
row in the current buffer. For ``rows[i]?.reserve(capacity)``, an absent
row skips the capacity expression. The `guarded array mutation test
<../../../Compiler/Tests/Frontend/Driver/guarded-array-mutations.test>`_
counts both index and capacity evaluations.

Access and snapshots
--------------------

Indexing, removal and iteration use the element type selected during
checking. A nullable cell carries its presence byte through these operations.
An indexed read extracts the payload when the frontend has proved presence.
The `array bindings <../../../Compiler/Backend/src/llvm/arrays.co>`_ use
the allocation size and alignment of the LLVM storage type for buffer
operations. See the `nullable cell tests
<../../../Compiler/Tests/Frontend/Driver/growable-nullable-cells.test>`_.

An indexed read captures a mutable array before an index expression can
replace it. An indexed write saves its coordinate and checks bounds
before the right-hand side. A compound update also saves the old cell
value. The store uses the current descriptor and length because either
can change while evaluating the right-hand side.

Lowering tracks local owners and temporary snapshots in
zero-initialized entry-block slots. Temporaries are released after the
statement consumes them. Exiting a block releases its locals, including
when a ``break``, ``continue``, or ``return`` crosses that block.
The `lifetime test <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-lifetime.co>`_
checks the live allocation count at scope boundaries. See `lifetime lowering
<../../../Compiler/Backend/src/lowering/ownership/buffers.co>`_ and the `linked driver test
<../../../Compiler/Tests/Frontend/Driver/growable-array.test>`_.

`Backend <index.rst>`__
