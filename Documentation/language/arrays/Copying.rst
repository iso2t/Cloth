.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Copying arrays
==============

Assigning a fixed-size array copies its elements. Once you have saved a
copy, you can update the original independently.

.. code-block:: text

   pub fn<int> main() {
       int<12>[2] values = [7, 9];
       def saved := values;
       values[1] = 42;
       return 1 |saved[1] != 9 || values[0] != 7|;
       return values[1] -> int;
   }

The write changes ``values[1]`` to 42. The `guarded return
<../guards/Jumps.rst>`_ checks that ``saved[1]`` still holds 9 and
``values[0]`` still holds 7. Both checks pass, so the program returns 42.

The ``:=`` in ``def saved := values;`` makes the copy immutable. Using ``=``
would allow changes to the copy as well.

When an element is a class reference, copying the array copies the
reference. The corresponding cells refer to the same instance, so
``copy[0] === items[0]`` is true immediately after the copy. Replacing
``items[0]`` with another instance leaves ``copy[0]`` pointing to the
first one. If ``items[0]`` owned that instance, replacement destroys it
and the copied handle becomes stale. See `Arrays and struct fields
<../ownership/AggregateOwnership.rst#arrays-and-struct-fields>`_ and the `class array copy example
<../../../Compiler/Tests/Frontend/Driver/Inputs/class-array-copy.co>`_.

To keep the original instance alive under a new owner, use
``std::move(items[i])`` for a nullable element or
``std::move(items[i], replacement)`` for a required element. Both keep
the array length and indices unchanged. See `Moving from fields and
array elements <../ownership/Moving.rst#moving-from-fields-and-array-elements>`_.

To transfer an entire fixed-size or growable array, use ``std::move(items)``.
The new owner takes any instances owned by its elements. See
`Moving arrays and structs <../ownership/AggregateOwnership.rst#moving-arrays-and-structs>`_.

Fixed-size array fields
-----------------------

Copying a struct also copies the elements of its fixed-size array fields.
In the `array field example <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-fields.co>`_,
``sample.cells[1] = 7`` updates the original struct. Its earlier copy
still holds 42 in that cell. Assigning a whole array to the field also
copies its elements. A rectangular field keeps the same row and column
order as an array local.

An eagerly bound struct local can lend a scalar cell of a stored,
non-nullable, one-dimensional fixed-size array field. The borrow stays
with that cell when the field or the entire struct is replaced.

.. code-block:: text

   typedef<struct> Row { pub int[2] cells; }

   pub fn<int> main() {
       Row row = {[1, 9]};
       Row saved := row;
       int i = 0;
       int& cell = row.cells[i];
       row.cells = [20, 9];
       return 2 |cell != 20|;
       row = {[40, 9]};
       cell += 2;
       return 1 |saved.cells[0] != 1|;
       return row.cells[0];
   }

Here ``cell`` names ``row.cells[0]`` throughout. Replacing the field sets
that element to 20. Replacing the entire struct sets it to 40. The final
addition changes it to 42 and leaves ``saved.cells[0]`` at 1.

You can also take ``&row.cells[i]`` or pass ``row.cells[i]`` to a reference
parameter. Cloth evaluates the index once and checks the field's bounds. The
borrow lasts at most as long as the local. An immutable struct supplies a
read-only borrow. Check a nullable cell again after any replacement that
could clear it.

A nullable field such as ``int<12>[2][2]? rows`` can hold a two-by-two
array or ``null``. Clearing ``sample.rows`` leaves an earlier struct
copy's cells available. Reassigning a two-by-two array makes the field
present again. A present array of empty rows also survives a copy and
passes a presence check.

A fixed-size array of structs copies the fields of every element. In the
`array of structs example <../../../Compiler/Tests/Frontend/Driver/Inputs/array-of-structs.co>`_,
``Row[1] saved := rows`` copies the row and its two cells. Replacing
``rows[0]`` makes ``rows[0].cells[1]`` read 7 while
``saved[0].cells[1]`` still reads 42. You can also update a single cell
directly with ``rows[0].cells[1] = 7``. An element bound by a
``for`` loop has its own copy of the cells.

`Arrays <index.rst>`__
