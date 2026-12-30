.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ranges and membership
=====================

The range ``1..4`` contains 1, 2 and 3. Write ``1..=4`` to include 4 as
well. The starting value is inclusive in both forms. Reversed bounds give an
empty range.

A numeric range literal has type ``std::Range<T>``. The endpoints share a
non-null numeric type ``T``. A literal can take its width from the other
endpoint.

Inside a `bit slice <BitSlices.rst#reading-integer-and-floating-point-bits>`_ such as
``word[7..4]``, the two numbers are inclusive bit positions. This use of
``..`` creates no range value.

Constructing a range
~~~~~~~~~~~~~~~~~~~~

The standard prelude makes ``Range`` available by name. Its public fields are
``start``, ``end`` and ``inclusive``. See the `range declaration
<../../../Compiler/Stdlib/StandardLibrary/src/std/range.co>`_.

To construct a range with a function call, import ``std::range``. The call
``std::range(1, 4)`` gives the same bounds as ``1..4``. With
``inclusive = true`` it gives ``1..=4``. The function infers ``T`` from its
arguments. To specify the width for two integer literals, write
``std::range<int<8>>(1, 4)``.

Floating-point endpoints must be finite, including in a brace initializer
such as ``Range<float> bounds = {low, high, true};``. A known non-finite
endpoint is a compile-time error. A computed NaN or infinity raises a
runtime error when Cloth constructs the range. Because the fields are
public, Cloth checks the endpoints again during membership tests,
comparisons and iteration.

Testing membership
~~~~~~~~~~~~~~~~~~

Write ``value : range`` to test membership. This function returns true for 1,
2 and 3.

.. code-block:: text

   fn<bool> within(int<8> n) {
       Range<int<8>> small := 1..4;
       return n : small;
   }

The value and endpoints must have the same numeric type. A literal takes its
type from context. Both ``16 : 13..16`` and ``0.5 : 0.0..0.5`` are false.
Changing ``..`` to ``..=`` makes both true. Testing NaN for membership always
gives false. See the `runnable membership example
<../../../Compiler/Tests/Frontend/Driver/Inputs/integer-range-membership.co>`_
and `endpoint types supported by native code
<../../compiler/driver/Arrays.rst#range-membership-and-comparison>`_.

You can also write ``value is range``. Both ``is`` and ``:`` take the
number on the left and the range on the right. In ``n is low + 1..high``,
the first endpoint is ``low + 1``.

Comparing a number and a range with ``==`` tests membership in either operand order.
``!=`` negates the result. Membership evaluates its operands once, from
left to right. An early return skips the remaining operands.
Membership and range equality can appear in a `constant initializer
<../bindings/Constants.rst>`_ when the operands
are constant. For example, ``const bool IN_BOUNDS = 42 is 0..=42;``
sets ``IN_BOUNDS`` to true.

For the order in which a loop visits the values, see `Integer ranges
<../control-flow/For.rst#integer-ranges>`_ and `Floating-point ranges
<../control-flow/For.rst#floating-point-ranges>`_.
To enforce membership on every write to a numeric local, use a
`declaration guard <../guards/Constraints.rst>`_
such as ``int n |0..=42| = 7;``.

Comparing two ranges
~~~~~~~~~~~~~~~~~~~~

The endpoint type, both endpoint values and the ``inclusive`` flag determine
equality. The integer ranges ``13..16`` and ``13..=15`` contain the same
numbers but compare unequal. Their ends differ. The ranges ``13..16`` and
``13..=16`` also differ because only the second includes 16.

Floating-point endpoints use equality at their declared precision.
For example, ``-0.0..1.0`` equals ``0.0..1.0``. Changing the latter
to ``0.0..=1.0`` makes the ranges unequal.

Two absent ranges compare equal. If only one is present, they compare
unequal. An empty range such as ``0..0`` is present, so it compares unequal
to an absent range.

`Operators <index.rst>`__
