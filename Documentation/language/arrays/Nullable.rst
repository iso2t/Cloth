.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Nullable arrays and elements
============================

A ``?`` marks the type immediately before it. In ``int?[]``, each
element can be ``null``. In ``int[]?``, the array itself can be ``null``.
For example, ``int?[2]`` can hold ``[0, null]``.

An ``int[2]?`` local can hold ``null`` or a pair of integers. Assigning
``[0, 0]`` makes the pair present. Inside ``if (pair != null)``, you can
read either cell and update it if ``pair`` is mutable. Copying the local
preserves its presence and cells. In the `nullable array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-fixed-array.co>`_, clearing
the original leaves the copy present with both zeros.

A present empty array also passes a presence check. Its length is zero,
so iteration skips the body and every index is out of bounds.

A struct can hold a nullable growable array. If ``row.cells`` holds
``[42]`` when you copy ``row``, assigning ``row.cells = null`` leaves
the copy's field present with one element, ``42``. Assigning ``[]``
to the field makes it present with length zero.

Nullable rows
-------------

In ``int[3]?[2]``, each of the three rows can be null or a pair of integers.
Write ``rows[i] = null`` to clear a row. Assigning a pair makes it present
again. In the `nullable row example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-array-rows.co>`_,
clearing a row leaves the saved copy's second row intact.

A growable ``int[]?[]`` can start with ``[null]`` and later accept a
present row of any length. Appending ``[]`` establishes an inner length
of zero. Later present rows must have that length, even after ``clear()``.
``removeAt`` returns the selected row with its presence and cells intact.

When to check again
-------------------

After ``if (rows[1] != null)``, you can read ``rows[1][0]`` directly in the
branch. A named integer constant can identify the same slot. Assigning
``rows[1] = [42];`` also makes the row available. If an integer cell is
nullable and known to be present, ``values[1]++`` and ``values[1] += 1``
preserve that knowledge.

For a local array, ``append`` and ``reserve`` preserve the check. Inserting or
removing a row at a known index greater than 1 also leaves this slot
in place. Check it again if the operation can replace or shift the row,
including when the position is unknown. The same rule applies to nullable
cells.

For a runtime index, bind ``int[2]? row := rows[i]`` and test
``row != null`` before indexing it. To visit each row, write
``for (int[2]? row <- rows)``.
The loop also visits absent rows. A present row of length zero passes
the presence test and has no cells to visit.

`Arrays <index.rst>`__
