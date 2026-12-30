.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Indexing and updates
====================

An array's first element is ``values[0]``. A valid index is an integer from
zero up to but excluding ``values::size``. An empty array has no valid index.
Reading or writing outside those bounds reports ``Cloth runtime error: array
index out of bounds``.

An array literal evaluates its elements from left to right. When reading
``values[i]``, Cloth saves the array value before evaluating ``i``.

Writing an element
------------------

In ``values[i] = expression``, Cloth evaluates ``i`` once and checks the
bounds before evaluating ``expression``. If computing the index could clear a
nullable array or row needed for the write, the compiler rejects the
assignment. Compute the index first, then check that the array or row is still
present.

A compound assignment also reads the old element before evaluating the
right-hand side. Numeric elements support ``+=``, ``-=``, ``*=``, ``/=``,
``%=`` and standalone ``++`` and ``--``. Integer elements also support bitwise
updates. For example, ``items[next()] ^= mask`` calls ``next()`` once and
toggles the selected bits in that element.

In ``values[i] += expression``, what happens if ``expression`` grows the
array or replaces it entirely? Cloth adds to the saved element and stores
the sum at the same index in the current array. If the replacement is too
short, the write fails with an out-of-bounds error.

For ``rows[r][c] = value``, Cloth evaluates and checks ``r`` first, then
``c``, and evaluates ``value`` only after both indices are in bounds. In
the `nested assignment example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array-write.co>`_,
``rows[1][2] = 7`` changes one cell. The earlier copy still holds 42 at
``saved[1][2]``, and the program returns 7.

In the `fixed-size array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-update.co>`__,
``values[index()] += 2`` changes 40 to 42. Each call to ``index()`` prints a
line, so the single line of output tells you the index was evaluated once.

For comparison with ``==`` and ``!=``, see `Array equality
<../operators/Equality.rst#array-equality>`_. For the values a
``for`` loop visits, see `Array iteration
<../control-flow/Iteration.rst#array-iteration>`_.

For native array support and the byte distance between integer elements,
see `Fixed-size arrays in object files
<../../compiler/driver/Arrays.rst#fixed-size-arrays>`_ and
`Integer storage layout <../../compiler/storage/Integers.rst>`_.

User-defined indexing
---------------------

To support ``items[i]``, declare ``operator [](Index i) -> T``. For writes,
declare ``operator []=(Index i, T value)`` and a bounds validator
``operator []?(Index i) -> bool`` on the setter's declaring type. The
validator can be private and must be read-only. A single write captures the
receiver and index, checks the index before evaluating the new value,
and checks it again before storing. In a `multiple assignment
<../bindings/MultipleAssignment.rst>`_, the value is already
available when the destination is selected. Cloth validates the index
before calling the setter. See the `List implementation
<../../../Compiler/Stdlib/StandardLibrary/src/std/collections.co>`_.

A compound update on a user-defined collection requires a getter and
setter that share the same bounds validator. A dedicated update on a
class element captures the handle returned by the getter and applies
the update to that object. A by-value update writes the changed element
back through the setter. If the right-hand side makes the captured index
invalid, the second check stops that write.

`Expressions <index.rst>`__
