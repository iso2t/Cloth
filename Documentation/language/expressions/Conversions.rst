.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Conversions and type tests
==========================

Write ``x -> T`` to convert ``x`` to type ``T``. Write ``x is T`` to test
whether ``x`` has that type.

Integer conversions
-------------------

When two integers differ in width or signedness, convert them to a common
type before using arithmetic or bitwise operators. A shift count can have a
different integer type from the value being shifted.

Narrowing an integer keeps the low bits. If ``x`` is an ``int`` holding 255,
``x -> int<8>`` gives -1. Widening a signed integer copies the sign bit into
the new bits. Widening an unsigned integer fills them with zeros.

Converting between integers and floats
--------------------------------------

An integer converted to a float rounds to the destination precision. For
example, ``int<97>::min`` converts exactly to ``float<64>`` because its
magnitude is a power of two. Adding one to that integer before the cast
gives the same floating-point result.

A cast such as ``x -> int<8>`` uses the width of the destination. A
floating-point operand is truncated toward zero before the integer
range check. Converting ``-128.75`` to ``int<8>`` gives -128.
Converting ``-129.0`` to the same type reports
``Cloth runtime error: invalid float-to-integer cast (NaN or out of range)``.
The same error applies to NaN and either infinity.

Precision in arithmetic
-----------------------

When two floats have different types, the result takes the wider type.
Arithmetic that mixes integers and floats uses a floating-point type at
least 32 bits wide.

Suppose ``h`` has type ``float<16>`` and ``d`` has type ``float<64>``. In
``(h + d) + 1.0001``, the inner sum has type ``float<64>``. That sum
determines the precision of ``1.0001``. Reversing the operands in the inner
sum makes no difference.

A literal next to a float of custom width generally takes that width. An
inferred sum with a 16-bit float is an exception. Both ``h + 1.0`` and ``1.0
+ h`` infer ``float<32>``. Writing ``float<16> y = h + 1.0;`` selects 16-bit
arithmetic. If ``d`` is zero, ``def x = d + 16777217.0;`` preserves
``16777217.0`` exactly.

At custom widths, ``%`` takes the remainder with the sign of the
dividend. For an integer exponent, ``**`` uses repeated squaring and
rounds each product to the operand width. A negative exponent first
takes the reciprocal. For fractional exponents, Cloth converts both
operands to ``float<64>``, calls the platform power function and rounds
its result to the requested width. This can lose precision or range.

Rounding and comparison
-----------------------

Widening a value cannot recover lost precision. A direct cast of
``16777217.0`` to ``float<64>`` preserves the value. In
``16777217.0 -> float -> float<64>``, the first cast rounds the value to
``16777216.0`` and the second preserves that rounded value.

In a comparison, a floating literal on either side of the operator takes the
precision of the other operand. For a nullable float, the payload type
supplies that precision. Suppose ``float<64> n = 16777217.0;``.

* ``n == 16777217.0`` is true. The literal has 64 bits.
* ``n == (null ?: 16777217.0)`` is also true. A bare ``null`` leaves the
  fallback's precision open. A typed nullable value would supply its own
  payload precision.
* ``n == (16777217.0 -> float)`` is false. The cast rounds the literal to
  ``16777216.0``.

Positive and negative zero compare equal. Ordered comparisons with NaN are false,
and NaN compares unequal to itself. The same rules apply to the
payloads of two present nullable floats.

Type tests
----------

In ``item is Gauge``, ``Gauge`` is the type to test for. If the name on the
right denotes a class state, ``is`` tests whether that state is active. See
`State tests <../states/index.rst>`_.

To define a conversion or a type test, put the target type after ``operator``.
For example, ``operator<int> ->()`` supplies a conversion to ``int`` and
``operator<int> is()`` supplies a boolean test for ``int``.

A type test requires a value type as its target. Since ``void`` describes
an empty result list, ``item is void`` reports ``C3029``. Use ``item == null``
to check whether a nullable value is absent. You can still use
``void::type`` to get the type descriptor and ``item -> void`` to discard
a result.

The built-in ``is`` test evaluates the operand once. For arrays, ranges,
strings, and structs, it compares the concrete Cloth type with the target.
Two structs with identical fields still have distinct types, and the type
arguments of a generic struct must match. Array tests compare element types and
declared dimensions. An ``int[]`` with two elements still has type
``int[]``. A range test compares the endpoint type, so an empty integer
range satisfies ``bounds is Range<int>``.

Nullable values
~~~~~~~~~~~~~~~

An absent value matches any nullable target. For ``Point? p``, ``p is Point``
is true when ``p`` holds a point, including one with all-zero fields.

A successful built-in test against a non-nullable type lets you read the
payload of a nullable binding, field, or array element at a constant index.
For example, the second half of ``text is string && text::size == 2`` can
read the size of a ``string? text``. A write that can change the tested
value invalidates the check. Neither ``text is string?`` nor a custom
``is`` operator proves presence.

Classes and interfaces
~~~~~~~~~~~~~~~~~~~~~~

For a present class or interface reference, the test uses the instance's
runtime type. For example, ``value is Item?`` accepts an absent value, an
``Item`` or an instance of a subclass of ``Item``.

A ``Number`` or ``Number?`` binding can hold an instance of a class that
implements ``Number``. After ``value is Amount`` succeeds, you can read
its public fields and update mutable ones through ``value``. A successful test
against another interface lets you call its methods. Reassigning the
binding ends that access.

`Expressions <index.rst>`__
