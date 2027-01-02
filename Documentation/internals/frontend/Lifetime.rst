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
keeps its own handles and list ownership facts. A handle carries a result
position and an index into the body's table of deletion sites. Copying a
path leaves the shared diagnostic sites unchanged.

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

Callable summaries
------------------

After body checking, the `ownership solver
<../../../Compiler/Frontend/src/semantic/ownership/callables/solve.co>`_
works with checked body IDs. Each specialization has its own parameter
and result types. The `call graph
<../../../Compiler/Frontend/src/semantic/ownership/callables/graph.co>`_
uses iterative depth-first traversal and reverse edges to group mutually
recursive calls. Acyclic callees run first. Within a group, a changed
summary queues the callers that depend on it. A recursive edge with no
known returning base supplies no result guarantee.

A move, a class result or a write to owned storage requires a flow walk.
An aggregate result alone needs no class result origins. Moves and writes
in its body still participate, including writes from callees. A forwarding
function can carry a possible unknown mutation without walking its body
when it has no more specific effects to resolve.

The `summary
<../../../Compiler/Frontend/src/semantic/ownership/callables/summaries.co>`_
distinguishes a requirement to pass an owner from a parameter's ability
to receive one. It records the move that imposes the requirement.
Result sources include the receiver, parameters, fresh allocation groups,
known members, absence and unknown values. Projections are limited to a
single symbolic member. A caller can instantiate a projection against a
known field or element and follow the resulting identity further.

The lifetime walk collects facts without reporting speculative errors.
Boolean tests on unmodified parameters can guard requirements and return
alternatives. The `argument mapper
<../../../Compiler/Frontend/src/semantic/ownership/callables/arguments.co>`_
resolves named arguments and defaults by position. A written argument
belongs to the caller's unit. A default belongs to the declaration that
provided it. A nested default that returns an earlier argument can
preserve that argument's identity. A caller guard constrains a requirement
only when the tested formal is unchanged on every visit to the call.
Unresolved tests leave both paths possible. Calls in an
`omitted default
<../../../Compiler/Frontend/src/semantic/ownership/callables/defaults.co>`_
can change the caller's storage before the function body runs. If a
helper unconditionally takes one field or list element and returns it,
the checker captures the incoming child before invalidating the slot.
A later default can refer to this argument. Supplying the argument
skips its default and its effects.

At a call the checker combines `result identities
<../../../Compiler/Frontend/src/semantic/ownership/callables/results.co>`_
with the captured arguments. The `destination checks
<../../../Compiler/Frontend/src/semantic/ownership/callables/destinations.co>`_
use the incoming storage for an extracted child and the updated storage
for a getter after replacement. A list getter can identify the owning
list even when the index is unknown. A later removal or opaque mutation
can invalidate that relationship. A returned alias can acquire a local
owner through a different parameter. If a surviving field or list has
already taken that owner, discarding the alias leaves it alive.

Before combining alternative identities, the checker records the
`retained results
<../../../Compiler/Frontend/src/semantic/ownership/objects/escapes.co>`_
that could carry each child out of a call. The first retained copy
takes the owner. A later result can own the child only on paths where
earlier retained results can all hold something else. If only one
result can keep the child alive, releasing or replacing that owner
also invalidates the child's aliases. For a temporary receiver, the
checker first verifies that the receiver still owns the child in the
original field. Extracting it breaks that dependency.

When every way for a child to escape requires the same boolean test,
a branch in the caller can establish that the call already destroyed
the child. The test must refer to the same unchanged parameter or
immutable local. The checker keeps this fact only on paths that made
the call. See the `diagnostic for both release sites
<../../../Compiler/Tests/Frontend/Semantic/callable-ownership-release.co>`_
and the `runtime cases
<../../../Compiler/Tests/Frontend/Driver/callable-ownership-survival.co>`_.

The checker applies `storage and cleanup effects
<../../../Compiler/Frontend/src/semantic/ownership/callables/effects.co>`_
to the caller's path. At a join it keeps possible effects from either
side and definite effects shared by both. Two parameters may refer to
the same storage. A summary records a set of writes, so the checker
cannot assume a clear preceded a removal or that two removals at the
same index took the same item. It drops the affected storage facts
when the order matters or an opaque operation can move the child.
For a projection on a named receiver, the checker can limit invalidation
to the affected containers and their possible aliases if every mutation
goes through a known receiver field.

During `cleanup
<../../../Compiler/Frontend/src/semantic/ownership/objects/cleanup.co>`_
the checker keeps unrelated list contents when the released objects
cannot run user code. A destructor on an owned field could transfer
a different list's items, so an unresolved cleanup drops that proof.
Clearing a list establishes an empty order even if its previous
contents were unknown.

The final walk checks actual uses and records whether each move has an
owner on every reaching path. A scoped owner is released when its block
or single-statement arm ends. A block expression can return an owner
from its last expression, which remains live in the enclosing scope.
Break and continue release owners in the scopes they leave. When two
branches disagree about a deletion, a stable immutable guard can
recover the deleted state if tested again.

For local lifetime checks, an immutable boolean copied from another
immutable boolean retains the original predicate, including a logical
negation. A writeable parameter or reference cannot establish this
relationship. Consecutive definite extractions from one field can
also prove the returned owners distinct. The path forgets that fact
when a write or unknown mutation could restore the earlier owner.

The `move lowering
<../../../Compiler/Backend/src/lowering/ownership/transfers.co>`_ can use
``cloth_rt_object_move_owned`` for a proven local. Both runtime entries
look up the live instance and transfer the cleanup slot into a temporary.
The general entry also verifies the registry's owner and binding. A
possible alias, an addressable slot and an unresolved result keep the
general check. See the `execution and IR tests
<../../../Compiler/Tests/Frontend/Driver/callable-ownership.co>`_.

`Frontend <index.rst>`__
