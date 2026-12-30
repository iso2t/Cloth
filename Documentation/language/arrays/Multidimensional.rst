.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Multidimensional arrays
=======================

Each pair of brackets introduces a dimension. The rank is the number
of dimensions. An extent is the length of one dimension.

Dimensions are written from the outside in. ``int[2][3]`` holds two rows
of three integers each. In ``int[][] rows = [[1, 2]]``, the first row
establishes a length of two for later rows. Assigning
``[[3, 4], [5, 6]]`` to ``rows`` changes the number of rows while
preserving their length.

Copying ``int[][]`` copies every row. After ``def saved := rows;``,
a write to ``rows[1][1]`` leaves ``saved[1][1]``
at its original value. Reading a row into a separate array local also
copies its cells.

Use one index per dimension. In the `rectangular array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array.co>`_, the second
row is ``[4, 5, 42]``, so ``rows[1][2]`` returns 42. Cloth checks the row
index before evaluating the column index. If the selected row is empty,
every column index is out of bounds.

`Arrays <index.rst>`__
