.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Equality and identity
=====================

Use ``==`` to compare values and ``!=`` for inequality. A user-defined
type can supply an `operator overload <Overloading.rst>`_. On class
instances, ``===`` tests whether both handles refer to the same instance.

Booleans and integers
---------------------

Converting an integer to ``bool`` produces
``false`` (0) for zero and ``true`` (1) for every positive or negative
nonzero value. A boolean binding, parameter, or return value accepts this
conversion. For example, ``bool ready = 0`` stores ``false``. A cast such as
``count -> bool`` makes the conversion explicit in a condition.

Built-in ``==`` and ``!=`` between a boolean and an integer convert the
integer to ``bool`` on either side. Thus ``false == 1`` is false,
``true == -2`` is true, and ``0 == false`` is true. A nullable value
preserves its absence through conversion.

Default equality
----------------

Two values of the same struct type, including its type arguments, compare
field by field by default. Cloth evaluates the left operand once, then the
right operand once. It visits all stored fields, including private fields,
in declaration order and stops at the first pair for which ``==`` is false.
Two values of the same empty struct type compare equal.

For a `variant <../declarations/Variants.rst>`__, generated equality
requires the same concrete type and comparable fields in every case.
Cloth evaluates each operand once, left to right, and compares the case
tags first. Different tags compare unequal. Equal tags select the active
payload for the same field-by-field comparison, stopping on the first
mismatch. Two occurrences of the same fieldless case compare equal.
For example, ``Token.Integer(1) != .Integer(2)`` is true.

.. code-block:: text

   typedef<struct> Point { pub int x, pub int y; }
   typedef<struct> UserKey {
       pub int id, pub int revision;
       pub operator ==(UserKey other) = id == other.id;
   }

As points, ``{7, 1}`` and ``{7, 2}`` differ in their second field. As user
keys, they compare equal because the applicable overload compares their IDs.
An overload taking a different type can coexist with the same-type default.
A matching private operator used outside its owner or a pair of equally
specific matches produces the usual access or ambiguity error. Distinct
struct types need an applicable operator to compare with each other.

For ``!=``, Cloth uses an applicable inequality overload if one exists.
Otherwise it negates ``==``, including field-by-field equality.

Two absent nullable values compare equal. If only one is present, they
compare unequal. Two present values use their payloads' equality rule.

Enums compare by case tag. Two ``typeinfo`` values compare equal when they
describe the same type. Function values cannot be compared with ``==`` or
``!=``.

Classes and interfaces
----------------------

When comparing two base-class or interface references with ``==``, Cloth looks
for a public comparison operator on the concrete type of the left instance.
The most specific overload that accepts the right operand wins. A tie
produces an ambiguity error at runtime before either body runs.

If no overload applies, the references compare by identity. Use ``===`` to ask
directly whether two references point to the same instance. The `equality
example
<../../../Compiler/Tests/Frontend/Driver/Inputs/equality-dispatch.co>`_
compares distinct objects with the same stored value through an interface and
as array elements.

When both ``Number`` values hold class instances, the same dispatch rules
apply. For example, two distinct instances of ``Amount`` can compare equal
by their stored value through ``Number`` or as elements of ``Number[]``.
A class instance compares unequal to a boxed primitive. Two boxed
primitives use their concrete type and value.

Array equality
--------------

Two arrays compare equal when they have the same shape and equal elements at
every position. To use ``==`` or ``!=``, the arrays must have the same
number of dimensions, the same element type and the same nullable markers
inside the array type. The declared lengths can differ. Array inequality
negates array equality.

Both operands are evaluated once, from left to right. If the arrays
themselves are nullable, two absent arrays compare equal. An absent
array compares unequal to any present array, including an empty array
or one containing only zeros. A plain array is always present.

Two present arrays of different lengths compare unequal. For fixed-size
arrays this rule applies to every dimension, even when one is empty.
For example, present ``int[0][3]`` and ``int[0][4]`` arrays compare
unequal. When the dimensions match, comparison
visits cells in row order and stops at the first unequal pair. Empty
arrays of the same shape compare equal.

Empty arrays and shape
~~~~~~~~~~~~~~~~~~~~~~

A growable rectangular array remembers its inner dimensions after ``clear()``.
Clearing ``[[1, 2]]`` leaves a width of two. A fresh ``int[][] rows = [];``
has an unknown width. Two unknown widths match each other. An unknown width
differs from every known width, including zero. These rules also apply when
all rows are absent.

An empty or all-null array literal in a comparison takes any missing
dimensions from the other operand. Thus ``rows == []`` tests whether
``rows`` is present and empty, even if its width is known. Comparing
with a stored array checks both shapes.

One-dimensional growable and fixed-size arrays can compare equal when their
element type, length and values match. Capacity has no effect on equality.
If the right operand changes the left array, the comparison uses the left
value saved before that change.

Comparing elements
~~~~~~~~~~~~~~~~~~

Struct elements use their ``==`` overload or the field-by-field default. For
nullable elements, two absent values compare equal and a present value
differs from an absent one. Two present values use the payload type's
equality rule. For example, ``[0, null]`` differs from ``[null, 0]``.

For arrays of nullable rows, comparison tests each row's presence
before its cells. An absent row compares unequal to a present empty row
or a present row containing only zeros. Declared inner extents still
count when every row is absent. For example, present ``int[2]?[0]`` and
``int[2]?[2]`` arrays compare unequal even when both hold
``[null, null]``.

Numeric range elements compare by start, end, and end inclusion. Changing
one element from ``13..15`` to ``13..=15`` makes the arrays unequal. In an
array with nullable range elements, ``null`` and the present empty range
``0..0`` also compare unequal.

Integer comparisons use every bit of the declared width. Two ``int<65>``
values can differ even if their low 64 bits match.

Boolean elements compare by truth value, characters by Unicode scalar value,
and enums with built-in equality by case tag. Distinct enum cases can carry
identical payloads and still compare unequal.

Floating-point elements compare at their stored precision. Positive and
negative zero compare equal at every width. An array containing NaN
compares unequal even to itself.

`Operators <index.rst>`__
