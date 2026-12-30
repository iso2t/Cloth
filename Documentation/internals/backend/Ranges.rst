.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ranges and loops
================

For a built-in range constructor, lower both endpoints in source order at
the checked numeric width. Floating-point construction checks both endpoints
for infinity and NaN before producing the range.

The `standard range struct
<../../../Compiler/Stdlib/StandardLibrary/src/std/range.co>`_ supplies the
storage layout. Its fields hold the start, the end, and a one-byte inclusion
flag in that order. An immutable local holds this aggregate in SSA. A
value-producing ``if`` selects the whole aggregate so the endpoints and flag
come from the same arm. See the `range representation
<../../../Compiler/Backend/src/lowering/ranges/value.co>`_ and `checked
storage layout <../../../Compiler/Backend/src/module/types.co>`_.

Locals and struct fields use the same range type from `range lowering
<../../../Compiler/Backend/src/lowering/ranges/value.co>`_. For ``Range<T>?``,
the standard nullable layout puts a presence byte before the aligned range
payload. Comparisons with ``null`` read that byte. The inclusion flag stays
inside the payload, so even the all-zero payload of ``0..0`` can be present.

When the frontend proves a local or field present, ``readValue`` projects
that payload for membership or iteration. The `nullable range driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-integer-range.test>`_
covers fallback evaluation. The `struct range field test
<../../../Compiler/Tests/Frontend/Driver/struct-range-fields.test>`_ checks
that clearing a field preserves the range in a previously copied struct.

Membership and comparison
-------------------------

For a built-in membership test, lower the operands in source order,
including when equality places the range first. Compare the member with
the start and end using the checked integer signedness or ordered
floating-point comparisons. The inclusion flag selects the upper-bound
test. ``!=`` negates the membership predicate before it becomes a Cloth
boolean. The `integer membership test
<../../../Compiler/Tests/Frontend/Driver/integer-range-membership.test>`_ and
`floating-point membership test
<../../../Compiler/Tests/Frontend/Driver/float-range-membership.test>`_ cover
endpoint effects, early returns, and both operand orders.

The frontend keeps the nullable range type when checking a conditional
operand. A literal range and a ``null`` branch can then share the other
operand's type.

For structural equality, evaluate the left range before the right. The
function ``equalRanges`` compares each pair of integer endpoints at its
checked width and the inclusion flags as LLVM predicates.

When one operand is nullable, wrap a plain range as a present value. If both
are present, use the structural comparison. Otherwise compare the presence
flags. This keeps an unused payload out of the result. Negate the resulting
predicate for ``!=``, then convert it to a Cloth boolean. The `range equality
driver test
<../../../Compiler/Tests/Frontend/Driver/integer-range-equality.test>`_ and
`nullable range equality driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-integer-range-equality.test>`_
check presence, field differences, operand effects and early returns.

Range loops
-----------

`rangeLoop <../../../Compiler/Backend/src/lowering/ranges/iteration.co>`_ uses the
checked counter type. A range written in the header supplies its
bounds directly. For a stored range, the loop extracts the bounds once
on entry. Both paths feed the same counter phi. The end test uses the
inclusion flag, with signed or unsigned comparisons for integers and
ordered comparisons for floats. The
`stored range test <../../../Compiler/Tests/Frontend/Driver/stored-integer-range-loop.test>`_
exercises repeated traversal and conditional bounds.

A range loop's ``continue`` goes to its step. For ``n = expression``, save
the counter the body left behind before evaluating the expression, which
can itself write to ``n``. The no-progress guard fires if the replacement
equals that saved value and would start another iteration. Use the block
after the guards as the predecessor for the phi node's next value. A step
that returns from the function contributes no back edge. The
`assignment driver test <../../../Compiler/Tests/Frontend/Driver/assignment-integer-range-loop.test>`_
exercises the side effects, and the `lowering tests
<../../../Compiler/Tests/Frontend/Driver/additive-integer-range-loop.test>`_ exercise positive and negative steps.

Rounding the counter
~~~~~~~~~~~~~~~~~~~~

Floating-point loops compare the rounded next counter with the saved counter
for every step, including the default increment. The loop also rounds its
bounds and step amount before comparing them. The `range checks
<../../../Compiler/Backend/src/llvm/scalar/guards.co>`_ reject non-finite
endpoints and steps. The `floating-point loop test
<../../../Compiler/Tests/Frontend/Driver/float-range-loop.co>`_ covers the
three native floating-point widths.

On 32-bit x86, the `x87 helpers
<../../../Compiler/Backend/src/llvm/scalar/x87.h>`_ store and reload the
result at the computation width. Half arithmetic uses a single-precision
intermediate before `conversion to half
<../../../Compiler/Backend/src/llvm/scalar/half.h>`_.

If an x87 sum, difference, product or quotient lands halfway between two
binary64 values, lowering rechecks the operation toward the other neighbor and
restores the caller's rounding mode before narrowing. This distinguishes an
exact tie from a value that first rounded to the midpoint in x87. See the
`arithmetic rounding test
<../../../Compiler/Tests/Frontend/Driver/float-arithmetic-rounding.co>`_.

Array and collection traversal
------------------------------

For an array, `iteration lowering
<../../../Compiler/Backend/src/lowering/arrays/iteration.co>`_ captures the
source before entering the body. A mutable source needs an owned snapshot
because the body can change a row that the loop has yet to visit. A read-only
local can lend its buffer directly.

The target-sized index advances along the outer dimension. With inline rows,
each load yields a whole row, even when it contains zero cells. For a
growable array, the entry branch skips an empty buffer and the back edge
uses the captured length.

Each iteration copies its element into a writable slot allocated once in the
function's entry block. A ``continue`` advances the index and a ``break``
exits the loop. The `array iteration driver test
<../../../Compiler/Tests/Frontend/Driver/fixed-array-iteration.test>`_ checks
row mutation, empty dimensions and nested traversal.

For a collection loop, lowering calls the ``foreach`` operator selected
by the frontend once and projects the checked slots
and element fields. A returned snapshot owns its growable buffers through
the loop exit. Assigning a struct or fixed array containing those buffers
copies the buffers before releasing the destination. Class disposal,
temporary cleanup and return-value transfers use the same per-type
operations. See `buffer ownership <../../../Compiler/Backend/src/lowering/ownership/buffers.co>`_.

`Backend <index.rst>`__
