.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Multiple assignment
===================

With several destinations, ``=`` evaluates and saves all results first.
Cloth then selects and writes each destination from left to right.
Destinations can include fields, array cells, bit slices, custom index setters,
pointer dereferences and calls returning writable references.

.. code-block:: text

   pub fn<int> main() {
       int i = 0;
       int[] values = [10, 20];
       i, values[i] = 1, 42;
       values[0], values[1] = values[1], values[0];
       return values[0];
   }

The first store changes ``i`` to 1, so the second writes 42 into
``values[1]``. The swap reads both elements before changing either
one. The program returns 42. A single assignment such as
``values[i] = next();`` selects its destination before calling ``next``.

Bit slices can also be destinations. For a byte ``word`` holding ``0xAB``, the
swap ``word[7..4], word[3..0] = word[3..0], word[7..4];`` gives ``0xBA``.

If the slices overlap, the later write wins on the shared bits. Starting with
``0xBA``, the assignment ``word[7..4], word[5..2] = 0, 15;`` first produces
``0x0A``, then ``0x3E``. A shared literal must fit each slice. For example,
``word[7..4], word[0] = 1;`` works, but 2 would overflow the single bit.

Grouped updates
---------------

Use one compound operator for all destinations. A single operand applies
to every target. A list or a multiple-result call supplies one operand
per position. Each target selects its own built-in operation or overload.

* Arithmetic updates accept ``+=``, ``-=``, ``*=``, ``/=``, ``%=`` and ``**=``.
  In ``x **= 2 ** 3;`` the exponent is eight. The operation follows the
  same arithmetic and conversion rules as ``**``.
* Bitwise updates accept ``&=``, ``|=``, ``^=``, ``<<=`` and ``>>=``.
  Shift counts can have a different integer width from the destination.
* Postfix ``++`` and ``--`` take no operand. For ``&&=``, ``||=`` and ``?:=``,
  see `Conditional assignment <ConditionalAssignment.rst>`_.

Assignments and updates are statements. Write ``x, y++;`` to increment
both. Use separate statements for different operators. A compound
assignment needs at least one writable destination.

.. code-block:: text

   fn<int, int> velocity() = 2, 3;

   fn<int> example() {
       int x, y = 10, 20;
       x, y += velocity();
       x, y += y, x;
       x, y++;
       return x + y;
   }

After ``velocity()``, the coordinates are 12 and 23. The next update uses both
original values, giving ``x = 12 + 23`` and ``y = 23 + 12``. Incrementing both
leaves 36 in each, so the function returns 72.

In ``x, _ += 1, log();``, Cloth still calls ``log()`` and discards its
single result. A postfix update accepts only writable targets.

An `assignment guard <../guards/Assignments.rst>`_ applies to the whole
group. If it passes, Cloth selects the destinations from left to right and
reads their original values. It then evaluates the operands in order,
computes the replacements and writes them from left to right. In
``items[first()], items[second()] *= factor();``, each call runs once. An
early return during operand evaluation skips every write.

Even a single compound update saves the original value. If ``x`` starts at 40
and ``replace(x)`` sets it to 100 and returns 2, then ``x += replace(x);``
leaves 42.

Repeating a known destination, as in ``x, x++;``, is an error. Two indices can
still select the same cell at run time. If ``i == j`` and the cell holds 10,
``items[i], items[j] += 1, 2;`` computes 11 and 12. The second write leaves
12.

A type’s own mutating operators run in destination order. A later operator can
therefore see earlier changes through an alias. Cloth checks constraints at
each write. If a write fails, the earlier changes stand. See `when Cloth
checks an invariant
<../guards/Invariants.rst#when-cloth-checks-the-invariant>`_.

`Bindings <index.rst>`__
