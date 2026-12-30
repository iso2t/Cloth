.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Borrows and object lifetimes
============================

A pointer variable and the storage it points to can have different lifetimes.
The `storage lifetime checker
<../../../Compiler/Frontend/src/semantic/ownership/storage_borrows.co>`_
records each possible target's declaration, scope and caller parameter
separately from the slot containing the pointer.

Writing to a known slot replaces its previous targets. A write through a
conditional address adds the new targets to each possible destination. Any
slot the write misses can keep its old value.

Conditional arms and result lists capture each returned address before later
writes can change its source. The `arm checker
<../../../Compiler/Frontend/src/semantic/control_flow/branches/arms.co>`_
checks the `result types and storage lifetime
<../../../Compiler/Frontend/src/semantic/control_flow/branches/results.co>`_
even for an arm skipped by a constant test. `BranchFlow
<../../../Compiler/Frontend/src/semantic/control_flow/branches/flow.co>`_
merges facts only from paths that can reach the next statement.

Loop effects
------------

The checker records pointer reads and writes in loops and deferred
blocks. It follows each level of indirection and adds possible targets
until no set grows, then checks the sources of returned addresses. This
is conservative when two branches depend on the same condition. At a
call, the parameter and result types determine how far to follow the
captured argument. See the `storage cases
<../../../Compiler/Tests/Frontend/Semantic/storage-reference-cases.test>`_
and `linked pointer results
<../../../Compiler/Tests/Frontend/Driver/storage-references.test>`_.

Object lifetime
---------------

The `object lifetime checker
<../../../Compiler/Frontend/src/semantic/ownership/object_lifetime.co>`_
shares one `ObjectContext
<../../../Compiler/Frontend/src/semantic/ownership/objects/context.co>`_
across the paths through a body. It assigns object identities and tracks
the implicit receiver. Each `ObjectPath
<../../../Compiler/Frontend/src/semantic/ownership/objects/paths.co>`_
keeps its own handles and list ownership facts.

A `handle <../../../Compiler/Frontend/src/semantic/ownership/objects/handles.co>`_
links a binding to an object identity. During a `parallel assignment
<../../../Compiler/Frontend/src/semantic/ownership/objects/bindings.co>`_,
the checker reads all sources before updating any bindings. After
``a, b = b, a;``, an earlier copy of ``a`` still refers to the object
now held by ``b``. When branches rejoin, two bindings remain aliases if
they selected the same pair of objects. A deletion is definite only if
every path reaching the join deleted the object.

The checker validates `accesses
<../../../Compiler/Frontend/src/semantic/ownership/objects/access.co>`_
before applying `expression effects
<../../../Compiler/Frontend/src/semantic/ownership/objects/effects.co>`_.
In the `deleted alias test
<../../../Compiler/Tests/Frontend/Semantic/deleted-alias.co>`_,
``list.append(std::move(item))`` transfers ownership to an
`OwningList <../../../Compiler/Frontend/src/semantic/ownership/objects/lists.co>`_.
Calling ``list.clear()`` triggers `cleanup
<../../../Compiler/Frontend/src/semantic/ownership/objects/cleanup.co>`_.
The later read of ``alias.value`` reports ``C3092`` and labels the
``clear`` call as the deletion site.

`Frontend <index.rst>`__
