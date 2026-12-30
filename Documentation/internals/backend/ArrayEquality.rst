.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Array equality
==============

For built-in array equality, the frontend checks rank and cell type.
`arrayComparison <../../../Compiler/Backend/src/lowering/arrays/equality.co>`_
evaluates both operands once in source order.
When a computed right operand can reassign a mutable left local, lowering
captures the left presence and any cells the comparison needs.

For a growable operand, lowering reads the descriptor's logical length. A
fixed-size peer supplies its declared length. ``compareBuffers`` enters the
cell loop only for two present arrays with equal, nonzero lengths. It loads
each cell at its checked type. Scalar comparison uses the full integer
width, the boolean truth value, the Unicode scalar value, or ordered
floating-point equality.

Even a comparison of a buffer with itself visits the cells because a NaN
compares unequal to itself. The `growable scalar tests
<../../../Compiler/Tests/Frontend/Driver/growable-scalar-arrays.test>`_
exercise signed zero and NaN at 16, 32 and 64 bits. The `linked traversal
tests
<../../../Compiler/Tests/Frontend/Driver/growable-array-traversal.test>`_
exercise mixed storage, empty buffers, and operand evaluation order.

If the shapes differ, only two absent arrays can compare equal. For matching
empty shapes the presence flags decide equality. Either way, there are no
cells to read.

For matching nonempty shapes, both arrays must be present to enter the cell
loop. Otherwise the comparison uses just the flags, so the contents of an
absent payload cannot affect the result. See the `nullable comparison test
<../../../Compiler/Tests/Frontend/Driver/nullable-fixed-array-equality.test>`_
for these paths and operand side effects.

Traversing rows and cells
-------------------------

Contiguous rows that are always present share a flat cell buffer.
Dividing its allocation size by the cell's stride gives the cell count, including
for padded integer types. A single target-sized index visits the cells in
row order and stops at the first unequal pair. The loop uses scalar
equality or range equality, preserving the cell type's
rules for NaN, null, and range end inclusion. See the `rectangular
comparison test <../../../Compiler/Tests/Frontend/Driver/rectangular-array-equality.test>`_
and the `range array test <../../../Compiler/Tests/Frontend/Driver/fixed-array-range-equality.test>`_.

Array equality walks contiguous dimensions in one
loop up to the next nullable row. Two absent rows compare equal.
A difference in presence ends the comparison. When both rows are
present, it recurses into their elements. An empty row still
has a presence tag to compare. The `nullable row driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-array-rows.test>`_ covers nested
row tags, equality after clearing or replacing a row, and a right
operand that reassigns the left array.

`Backend <index.rst>`__
