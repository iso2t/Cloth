.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Operators
=========

In ``2 + 3 * 4`` the multiplication is evaluated before the addition,
giving 14. Parentheses change the grouping, so ``(2 + 3) * 4`` gives 20.
Exponentiation groups from the right. ``2 ** 3 ** 2`` means
``2 ** (3 ** 2)``.

Grouping
--------

From weakest to strongest, the binary operators group as follows.

#. ``?:`` (nullable fallback)
#. ``|>`` (`pipeline <Pipelines.rst>`_)
#. ``||``
#. ``&&``
#. ``|`` (integer bitwise OR)
#. ``^`` (integer bitwise XOR)
#. ``&`` (integer bitwise AND)
#. ``==``, ``!=``, and ``===``
#. ``<``, ``<=``, ``>``, ``>=``, ``:``, and ``is``
#. ``..`` and ``..=``
#. ``<<`` and ``>>`` (integer shifts)
#. ``->`` (conversion)
#. ``+`` and ``-``
#. ``*``, ``/``, and ``%``
#. ``**``

Fallback and exponentiation associate to the right. A leading numeric
sign applies after exponentiation, so ``-2 ** 2`` gives -4.
``!`` negates a boolean. Parenthesize the part you want to evaluate first.

Pipelines group from the left. In ``a || b |> check(_) ?: false``,
``check`` receives the result of ``a || b`` and the fallback applies to
the result of ``check``. The braced form ``a || b { |> check(_) } ?: false``
takes the same input. The closing brace ends the last stage, so
``x { |> convert(_) } + 1`` adds one to the result just like
``(x |> convert(_)) + 1``.

The postfix `match expression <../statements/ControlFlow.rst#match-expressions-and-statements>`_
binds before binary operators. Write ``(x + y)... { ... }`` to match the
sum. In ``x + y... { ... }`` the subject is ``y``.

Guard pipes and bitwise OR
--------------------------

Whitespace on either side of a guard pipe is optional. This applies to
every `match arm <../statements/ControlFlow.rst#patterns-and-guards>`_,
`declaration guard <../statements/Bindings.rst#numeric-binding-constraints>`_,
`loop guard <../statements/ControlFlow.rst#loop-guards>`_,
`jump guard <../statements/ControlFlow.rst#jump-guards>`_,
`function or method guard <Calls.rst#function-and-method-guards>`_,
`struct or class guard <../types/Declarations.rst#struct-and-class-guards>`_,
`state guard <../objects/States.rst#state-guards>`_, and
`assignment guard <../statements/Bindings.rst#assignment-guards>`_.

For a boolean guard, put one or more conditions between the same two
pipes. Separate them with commas, as in ``|ready, enabled || force|``.
Each condition must produce a non-nullable ``bool``. Cloth checks them
once each in written order and stops at the first false result. Earlier
effects remain. A successful test can establish facts for the remaining
conditions and the guarded code.

.. code-block:: text

   fn<int> first(int[] values, bool enabled, bool force)
       |enabled || force, values::size > 0, values[0] > 0| = values[0];

Here ``enabled || force`` is one condition. The second protects the
index in the third. A call with an empty array and ``enabled`` set to
``true`` fails precondition 2 of 3. Writing ``|a && b|`` gives one
condition, while ``|a, b|`` gives two with separate diagnostic locations.

Only commas at the outer level separate conditions. In
``|valid(x, y), n == |(1, 2)|`` both the call and the comparison keep
their own commas. Empty items, trailing commas and repeated pairs of
pipes are invalid. ``|a||b|`` means ``|a || b|``. A numeric declaration
guard still takes exactly one range, as in ``int n |0..=42| = 0;``.
See the `executable guard lists
<../../../Compiler/Tests/Frontend/Driver/guard-lists.co>`_ and
`validity cases <../../../Compiler/Tests/Frontend/Semantic/guard-list-cases.test>`_.

For a trailing guard, the closing pipe comes immediately before the
statement's ``;`` or a match arm's ``=``. The last eligible top-level pipe
before that closing pipe starts the guard. Earlier infix pipes belong
to the value or pattern. Pipes inside a nested expression and the
prefix of a comparison group like ``n == |(1, 2)`` stay in that expression.

* ``return a|b;`` returns the bitwise OR of ``a`` and ``b``.
* ``return a|b|ready, ok|;`` returns that value when both tests pass.
* ``when READ|WRITE|verbose|=1;`` matches the combined mask and tests
  ``verbose`` before taking the arm.
* ``flags|=mask|ready|;`` applies the compound assignment ``|=`` conditionally.
* ``found||=search()|ready|;`` calls ``search`` only when ``ready`` is
  true and ``found`` is false.

Use parentheses to put a bitwise expression inside a condition, as in
``return value | (bits | mask) == wanted |;``. Logical OR is still ``||``.
See the `executable spacing examples <../../../Compiler/Tests/Frontend/Driver/guard-spacing.co>`_.

Quantified comparisons
----------------------

Use ``|(...)`` to ask whether **any** comparison succeeds and ``&(...)``
to ask whether **all** succeed. Write the left operand and operator once.

.. code-block:: text

   typedef<enum> Mode { pub Tree, pub Symbols, pub Check, pub Tokens; }

   fn<bool> needsParser(bool ok, Mode mode) =
       ok && mode == |(.Tree, .Symbols, .Check);

   fn<bool> invalid(string kind) = kind != &("library", "executable");
   fn<bool> qualifies(int score, int minimum, int target) =
       score >= &(minimum, target);

For ``==`` and ``!=`` with an enum on the left, a leading dot selects a case
of that enum. Both ``mode == .Tree`` and ``mode == Mode.Tree`` test the same
case. The usual visibility rules apply.

The quantifier joins the results of the individual comparisons. In
particular, ``kind != &(a, b)`` means ``kind != a && kind != b``.
Writing ``kind != |(a, b)`` means ``kind != a || kind != b``, which is
always true for two distinct strings.

Cloth evaluates the left operand once, then visits alternatives from left
to right. Any-of stops at the first true comparison. All-of stops at the
first false comparison. For example, ``next() == |(0, limit())`` calls
``next()`` once and skips ``limit()`` when the result is zero. Each comparison
uses its own ordinary operator resolution. All alternatives must type check,
including ones skipped in a constant initializer.

Quantifiers follow ``==``, ``!=``, ``===``, ``<``, ``<=``, ``>``, ``>=``, ``:``
or ``is``. Each group requires at least two comma-separated alternatives.
The single-operand form ``&(x)`` keeps its address-of meaning.
Groups can nest. For example, ``file is &(Readable, |(Writable, Seekable))``
requires ``Readable`` and at least one of the other two interfaces.
See the `runnable comparisons
<../../../Compiler/Tests/Frontend/Driver/quantified-comparisons.co>`_ for
range, type, and state tests and a trace of evaluation order.

Ranges and membership
---------------------

``low .. high`` excludes the ending value. ``low ..= high`` includes it.
A numeric range literal produces the standard library struct
``std::Range<T>``. Both endpoints share a non-null numeric type. A typed
endpoint can supply the width of a literal peer. Floating-point endpoints
must be finite. A known non-finite endpoint is a source error. A computed
NaN or infinity raises a runtime error when the range is constructed.
The same checks apply to a brace initializer such as
``Range<float> bounds = {low, high, true};``. Membership, range equality,
and iteration check the current endpoints of stored floating-point ranges
because their public fields can change.

Inside a `bit slice <#reading-integer-and-floating-point-bits>`_ such as
``word[7..4]``, the two numbers are inclusive bit positions. This use of
``..`` creates no range value.

The standard prelude supplies the name ``Range``. Import ``std::range`` to
call the factory. For example, ``std::range(1, 4)`` gives the same bounds
as ``1..4``, and ``std::range(1, 4, inclusive = true)`` gives ``1..=4``.
The factory infers ``T`` from its arguments. With two integer literals,
write ``std::range<int<8>>(1, 4)`` to request eight-bit endpoints.
The public fields are ``start``, ``end``, and ``inclusive``. See the
`range declaration <../../../Compiler/Stdlib/StandardLibrary/src/std/range.co>`_.

.. code-block:: text

   fn<bool> within(int<8> n) {
       Range<int<8>> small := 1..4;
       return n : small;
   }

Write ``value : range`` to test membership. The example includes 1, 2,
and 3. With an inline range, ``16 : 13..16`` is false and
``16 : 13..=16`` is true. The same rule makes ``0.5 : 0.0..0.5`` false
and ``0.5 : 0.0..=0.5`` true. A NaN member always tests false.
Reversed bounds contain no values. The value
and endpoints must have the same numeric type. A numeric literal takes
its type from its context. See the `runnable membership example
<../../../Compiler/Tests/Frontend/Driver/Inputs/integer-range-membership.co>`_ and
`endpoint types supported by native code
<../../compiler/driver/Objects.rst#range-membership-and-comparison>`_.

You can also write ``value is range``. Both ``is`` and ``:`` take the
number on the left and the range on the right. In ``n is low + 1..high``,
the first endpoint is ``low + 1``. See the `membership examples
<../../../Compiler/Tests/Frontend/Driver/range-is-membership.co>`_.

Comparing a number and a range with ``==`` tests membership in either operand order.
``!=`` negates the result. Membership evaluates its operands once, from
left to right. An early return skips the remaining operands.
Membership and range equality can appear in a `constant initializer
<../source/Visibility.rst#file-and-type-constants>`_ when the operands
are constant. For example, ``const bool IN_BOUNDS = 42 is 0..=42;``
sets ``IN_BOUNDS`` to true.

For the order in which a loop visits the values, see `Integer ranges
<../statements/ControlFlow.rst#integer-ranges>`_ and `Floating-point ranges
<../statements/ControlFlow.rst#floating-point-ranges>`_.
To enforce membership on every write to a numeric local, use a
`declaration guard <../statements/Bindings.rst#numeric-binding-constraints>`_
such as ``int n |0..=42| = 7;``.

Comparing two ranges
~~~~~~~~~~~~~~~~~~~~

Two ranges of the same endpoint type compare equal when their starts,
ends, and inclusion of the end all match. A copy of ``13..16`` compares
equal to the original. ``(13..16) != (13..=16)`` is true because the
inclusion flags differ. ``(13..16) != (13..=15)`` is also true because
the ends differ. See the `runnable range equality example
<../../../Compiler/Tests/Frontend/Driver/Inputs/integer-range-equality.co>`_.

Floating-point endpoints use equality at their declared precision.
For example, ``-0.0..1.0`` equals ``0.0..1.0``. Changing the latter
to ``0.0..=1.0`` makes the ranges unequal. See the `floating-point
range comparisons <../../../Compiler/Tests/Frontend/Driver/float-range-equality.co>`_.

Two absent ranges compare equal. If exactly one range is present, the
ranges compare unequal. When both are present, Cloth checks the endpoints
for finiteness if they are floats, then compares the bounds and end inclusion
flags. A present ``0..0`` therefore compares equal
to another ``0..0`` and unequal to an absent range. ``!=`` gives the
opposite result in each case. See the
`nullable range equality example <../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-integer-range-equality.co>`_.

Integer arithmetic
------------------

Addition, subtraction, multiplication, and exponentiation wrap at the
operand width. Adding 1 to an ``int<12>`` with value 2047 produces
-2048 on both target widths. Unary ``~`` flips every bit at that width.
Integer comparisons use the signedness and width of the checked operand
type. See the `integer examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/primitive-integers.co>`_.

Bitwise AND (``&``) keeps bits set in both operands, OR (``|``) keeps bits
set in either operand, and XOR (``^``) keeps bits set in exactly one.
For example, ``46 & 43`` gives 42, ``46 | 43`` gives 47, and ``46 ^ 43``
gives 5. Both operands must have the same integer type.
A literal can take its type from the other operand. The result keeps
that type, including its width and signedness. Both operands are
evaluated once, from left to right, even when the first is zero.

Write ``(flags & mask) == mask`` to test whether all the selected bits
are set. A cast binds more tightly than ``&``, so ``n -> int & mask``
means ``(n -> int) & mask``. See the
`runnable bitwise AND example <../../../Compiler/Tests/Frontend/Driver/integer-bitwise-and.co>`_.

A left shift (``<<``) fills the low bits with zeros and discards bits past
the declared width. A right shift (``>>``) copies the sign bit for signed
integers and fills the high bits with zeros for unsigned integers.
For example, shifting an ``int<8>`` holding -3 right by one gives -2.
Shifting an ``unsigned int<8>`` holding 253 right by one gives 126.

The result has the left operand's integer type. A literal on the left
can take its type from the result context. The count can have any
integer type, including ``usize``. For a 12-bit value the valid counts
are 0 through 11. A count of zero returns the original value. Cloth
diagnoses an invalid count at compile time when it knows the count and
width, and checks a computed count at runtime before narrowing it.

.. code-block:: text

   fn<unsigned int<12>> toggle(unsigned int<12> flags, usize bit) {
       unsigned int<12> mask = 1 << bit;
       return flags ^ mask;
   }

``toggle(0x800, 3)`` returns ``0x808``. On a mutable integer, use
``flags |= mask`` to set the selected bits, ``flags &= ~mask`` to clear
them, or ``flags ^= mask`` to toggle them. Use ``<<=`` and ``>>=`` to
shift in place. See the
`runnable bitwise examples <../../../Compiler/Tests/Frontend/Driver/integer-bitwise.co>`_.

Signed division truncates toward zero. A nonzero remainder has the
sign of the dividend, so ``-7 / 3`` gives -2 and ``-7 % 3`` gives -1.
The operators ``/``, ``%``, ``/=``, and ``%=`` evaluate both operands
once in source order.

The compiler diagnoses division and power errors in literal operands
and checks known shift counts. In a `constant initializer
<../source/Visibility.rst#file-and-type-constants>`_, these diagnostics
apply only to operations the compiler evaluates. An arithmetic or conversion
error at runtime flushes standard output, writes one diagnostic to standard
error, and ends the program with status 1.

.. list-table::
   :header-rows: 1

   * - Operation
     - Compile-time diagnostic
     - Runtime message
   * - Integer division or remainder by zero
     - ``C3050``
     - ``Cloth runtime error: integer division by zero``
   * - Signed minimum divided by -1, including remainder
     - ``C3051``
     - ``Cloth runtime error: signed integer division overflow``
   * - Integer power with a negative exponent
     - ``C3018``
     - ``Cloth runtime error: negative integer exponent``
   * - Negative shift count or count at least as large as the left operand's bit width
     - ``C3149``
     - ``Cloth runtime error: shift count out of range``

Reading integer and floating-point bits
---------------------------------------

Use ``x[hi..lo]`` to read both endpoint bits and every bit between
them. Bit zero is the least significant bit, regardless of byte order.
Bit ``lo`` becomes bit zero of the result. For example,
``flags(0x1A2B3C4D)`` returns ``0xA2``.

.. code-block:: text

   fn<unsigned int<8>> flags(unsigned int<32> header) = header[27..20];

For an ``int<N>``, ``unsigned int<N>`` or ``float<N>``, the result has type
``unsigned int<K>``, where ``K = hi - lo + 1``. Plain ``int``, ``unsigned int``
and ``float`` have 32 bits. Reading ``x[i]`` is equivalent to ``x[i..i]``
and produces an ``unsigned int<1>`` with value 0 or 1. To use a bit as
a ``bool`` condition, compare it with 1.

Signed integers expose their two's-complement bits. Given
``int<5> x := -2;``, the full slice ``x[4..0]`` gives 30 and ``x[4..1]``
gives 15.

A floating-point slice reads the stored encoding, including the sign
of zero and the payload of a NaN. For example, ``SINGLE_BITS`` below
is ``0xC048F5C3`` and the biased exponent is 128. The numeric conversion
``SINGLE -> int`` gives -3.

.. code-block:: text

   const float SINGLE = -3.14;
   const unsigned int SINGLE_BITS = SINGLE[31..0];
   const unsigned int<8> EXPONENT = SINGLE[30..23];

The compiler evaluates slices of constants at compile time. For a
floating-point value, use the `effective width <../types/Types.rst#floating-point-widths>`_
as ``N``. For example, ``float<2>`` has four bits and its sign is bit 3.
Padding in storage is outside the slice.

On 32-bit x86, a direct slice preserves the stored bits of a signaling
NaN. Passing or returning a floating-point value through an x87 register
can quiet the NaN. To preserve the exact encoding across a call, pass
or return the full-width unsigned slice, such as ``value[31..0]`` for
a ``float<32>``. See the
`encoding round trips <../../../Compiler/Tests/Frontend/Driver/bit-slicing-writes.co>`_.

The indices must be compile-time integer expressions satisfying
``0 <= lo <= hi < N``. Named constants work in either position, including
constants of type ``isize`` or ``usize``. The number being sliced must have
a fixed width. A nullable number must be known to be present. In a generic
function, the indices must be known when the declaration is checked.
The compiler checks the bounds again at each concrete width.

Cloth evaluates ``x`` once. Its type determines how to interpret the
brackets. In ``words[i][7..4]``, the array index ``i`` can vary at runtime.
Only the bit positions must be constant. Writing ``..=`` or passing a
stored range to a number is an error. An overloaded indexer that takes
a ``Range<int>`` still accepts ``view[2..=7]``. See the
`integer bit slices <../../../Compiler/Tests/Frontend/Driver/bit-slicing.co>`_
and `indexing examples
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-compatibility.co>`_.

Writing integer and floating-point bits
---------------------------------------

Use ``=`` to replace bits in a mutable number. The replacement must
have type ``unsigned int<K>`` for a selection of ``K`` bits. An integer
literal must fit that width. For example, ``header[19] = 2;`` is an
error because one bit can hold only 0 or 1.

.. code-block:: text

   fn<unsigned int> withFlags(unsigned int header, unsigned int<8> field) {
       header[27..20] = field;
       return header;
   }

   fn<float> clearSign(float value) {
       value[31] = 0;
       return value;
   }

``withFlags(0x1A2B3C4D, 0xFF)`` returns ``0x1FFB3C4D``.
``clearSign(-3.14)`` returns ``3.14`` by clearing the sign bit.
A full-width write replaces the entire encoding. For a 32-bit float,
``value[31..0] = 0x3F800000;`` sets ``value`` to ``1.0``. A
`numeric conversion <#numeric-conversions>`_ keeps its usual meaning.
Given ``unsigned int raw := 0x3F800000;``, the expression ``raw -> float``
gives ``1065353216.0``.

A single assignment selects the containing number once, before the
right side runs. The write preserves the other bits as they are
when the right side finishes. For example, if ``change(word)`` changes
``word`` from ``0xA0`` to ``0xB0`` and returns 5, then
``word[3..0] = change(word);`` leaves ``word`` equal to ``0xB5``.
An `assignment guard <../statements/Bindings.rst#assignment-guards>`_
such as ``word[0] = 1 |ready|;`` skips both sides when false.
A `binding constraint <../statements/Bindings.rst#numeric-binding-constraints>`_
applies to the entire updated number.

The number can be a local, field, array cell or other writable storage.
A slice itself has no address. You cannot borrow it, write through
a second slice such as ``word[7..4][0]``, or modify a temporary copy.
Slices support plain ``=``, including
`multiple assignment <../statements/Bindings.rst#multiple-assignment>`_.
Compound assignments, conditional assignments and postfix updates
on slices are errors. See the
`runnable bit writes <../../../Compiler/Tests/Frontend/Driver/bit-slicing-writes.co>`_.

Numeric conversions
-------------------

Arithmetic and bitwise masks on two typed integers require matching
operand types. Choose the conversion explicitly when the widths or signedness
differ. A shift count has its own integer type.
Narrowing an integer keeps the low bits. Widening a signed integer
extends its sign, and widening an unsigned integer fills with zeros.
For example, casting an ``int`` variable holding 255 to ``int<8>`` gives -1.

Converting a wide integer to a float rounds to the destination precision
on both target widths. For example, ``int<97>::min`` converts exactly to
``float<64>`` because its magnitude is a power of two. Adding one to that
integer before the cast gives the same floating-point result. See the
`wide conversion examples <../../../Compiler/Tests/Frontend/Driver/wide-float-conversions.co>`_.

A cast such as ``x -> int<8>`` uses the width of the destination. A
floating-point operand is truncated toward zero before the integer
range check. Converting ``-128.75`` to ``int<8>`` gives -128.
Converting ``-129.0`` to the same type reports
``Cloth runtime error: invalid float-to-integer cast (NaN or out of range)``.
The same error applies to NaN and either infinity. See the
`float-to-integer examples <../../../Compiler/Tests/Frontend/Driver/float-to-integer.test>`_.

In arithmetic, Cloth uses the promoted type of a nested operation to
choose the precision of an adjacent floating literal. Given a
``float<16> h`` and a ``float<64> d``, both ``(h + d) + 1.0001`` and
``(d + h) + 1.0001`` use a 64-bit literal.

For two different floating-point types, the wider type determines
the result. A mixed integer and floating-point calculation uses at least
32 bits of floating-point width. A floating literal beside a custom-width
float takes the peer's width. In an inferred sum with a ``float<16>``
operand, the literal uses 32 bits. If ``d`` is zero,
``def x = d + 16777217.0;`` preserves ``16777217.0`` exactly.
Both ``h + 1.0`` and ``1.0 + h`` infer ``float<32>``. Writing
``float<16> y = h + 1.0;`` selects 16-bit arithmetic.

At custom widths, ``%`` takes the remainder with the sign of the
dividend. For an integer exponent, ``**`` uses repeated squaring and
rounds each product to the operand width. A negative exponent first
takes the reciprocal. For fractional exponents, Cloth converts both
operands to ``float<64>``, calls the platform power function and rounds
its result to the requested width. This can lose precision or range.

Casting a floating literal directly to ``float<64>`` also rounds it at
64 bits. Widening an earlier result keeps any rounding that already
occurred. For example, ``16777217.0 -> float -> float<64>`` gives
``16777216.0``.

When a floating-point value is compared with a floating literal, the literal
uses the value's precision on either side of the operator. For example,
given ``float<64> n = 16777217.0;``, both ``n == 16777217.0`` and
``n == (null ?: 16777217.0)`` are true. A bare ``null`` leaves the fallback
literal's precision open. A typed nullable operand supplies its own
payload precision to the fallback.
An explicit cast to ``float`` rounds the literal to ``16777216.0``, so
``n == (16777217.0 -> float)`` is false. Equality with a nullable float
uses the payload's precision. See the `floating-point examples
<../../../Compiler/Tests/Frontend/Driver/float-literal-precision.co>`_.

Positive and negative zero compare equal. Ordered comparisons with NaN are false,
and NaN compares unequal to itself. The same rules apply to the
payloads of two present nullable floats.

Operator overloads and equality
-------------------------------

A user-defined type can supply an operator for its values. Cloth uses the
applicable overload in preference to the built-in operation. Operators are
private by default. Write ``pub operator`` when callers outside the declaring
type should be able to use one.

.. code-block:: text

   typedef<struct> Position {
       int offset;
       pub operator ==(Position other) = offset == other.offset;
       pub operator +(int step) -> Position = { offset + step };
   }

The receiver normally appears on the left. A final ``self`` in the parameter
list places it on the right. Operands are required parameters. An exact
match takes precedence over a compatible one, and equally specific matches
are ambiguous. A class may declare ``==(Item)`` for a particular operand
type, ``==(Object)`` for a general operand, or both.

An operand context such as ``operator<string> ==()`` supplies a value for
comparison with a string. Cloth first looks for a full binary overload.
Each selected context runs immediately after Cloth evaluates its operand.
For example, if ``view`` declares ``operator<Range<int>> ==()`` and
``bounds`` is a ``Range<int>``, both ``view == bounds`` and ``bounds == view``
call the operator once and compare the two ranges. See the
`range equality example <../../../Compiler/Tests/Frontend/Driver/range-equality-context.co>`_.

An operand context can use ``int<auto>`` or ``float<auto>`` to take its
width from the other operand. In the
`generic function example <../../../Compiler/Tests/Frontend/Driver/generic-numeric-widths.co>`_,
``addGauge<T>`` adds a ``Gauge`` to an ``int<9>``. The integer supplies the
9-bit width even when the caller chooses a different ``T`` for the third argument.

When an operator omits its result type, Cloth infers it from the body
after choosing the width. In the
`operator context tests <../../../Compiler/Tests/Frontend/Driver/operator-context-values.co>`_,
``Scale`` supplies ``1.0 + (1.0 -> float<auto>)``. With a ``float<16>``
operand, the cast uses 16 bits and the sum uses 32 bits. With a
``float<64>`` operand, both use 64 bits.

Evaluation and updates
----------------------

Built-in ``a && b`` evaluates ``b`` only if ``a`` is true. Built-in
``a || b`` evaluates it only if ``a`` is false. These rules also apply when
an operand context supplies a boolean. Skipping the right operand skips its
context as well. In ``a ?: b``, the fallback and its operand context run only
when the left value is absent. A present ``false``, ``0.0``, or ``'\0'`` skips
the fallback. The `operand context examples
<../../../Compiler/Tests/Frontend/Driver/operator-context-values.co>`_ show how
string concatenation captures its left value and how a context can supply
a nullable value to ``?:``.

An explicit binary overload evaluates both operands in source order,
including overloads of ``&&``, ``||``, and ``?:``. A dedicated compound
update such as ``+=`` takes precedence over applying the arithmetic
operator and assigning its result. This includes ``**=`` for exponentiation.
Updates return ``void``. In a `grouped update
<../statements/Bindings.rst#grouped-updates>`_, each destination resolves
its operator independently.

The `conditional assignments
<../statements/Bindings.rst#conditional-assignment>`_ ``&&=``, ``||=`` and
``?:=`` have their own short-circuit rules. They cannot be overloaded
and never dispatch to a binary overload.

To support ``items[i]``, declare ``operator [](Index i) -> T``. For writes,
declare ``operator []=(Index i, T value)`` and a bounds validator
``operator []?(Index i) -> bool`` on the setter's declaring type. The
validator can be private and must be read-only. A single write captures the
receiver and index, checks the index before evaluating the new value,
and checks it again before storing. In a `multiple assignment
<../statements/Bindings.rst#multiple-assignment>`_, the value is already
available when the destination is selected. Cloth validates the index
before calling the setter. See the `List implementation
<../../../Compiler/Stdlib/StandardLibrary/src/std/collections.co>`_.

A compound update on a user-defined collection requires a getter and
setter that share the same bounds validator. A dedicated update on a
class element captures the handle returned by the getter and applies
the update to that object. A by-value update writes the changed element
back through the setter. If the right-hand side makes the captured index
invalid, the second check stops that write. See the `executable indexed
update example <../../../Compiler/Tests/Frontend/Driver/Inputs/operator-dispatch.co>`_.
For built-in arrays, see `Indexing and updates
<../types/Arrays.rst#indexing-and-updates>`_.

Use a target selector for a conversion or a type test. For example,
``operator<int> ->()`` supplies a conversion to ``int``, and
``operator<int> is()`` supplies a boolean test for that target.
In ``item is Gauge`` the target is a type. For a class's named states the
same syntax tests whether that named state is active, as in `State tests
<../objects/States.rst>`_.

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

An absent value matches any nullable target. For ``Point? p``, ``p is Point``
is true when ``p`` holds a point, including one with all-zero fields.

A successful built-in test against a non-nullable type lets you read the
payload of a nullable binding, field, or array element at a constant index.
For example, the second half of ``text is string && text::size == 2`` can
read the size of a ``string? text``. A write that can change the tested
value invalidates the check. Neither ``text is string?`` nor a custom
``is`` operator proves presence.

For a present class or interface reference, the test uses the instance's
runtime type. For example, ``value is Item?`` accepts an absent value,
an ``Item``, or an instance of a subclass of ``Item``. See the `native
type test example <../../../Compiler/Tests/Frontend/Driver/Inputs/value-type-tests.co>`_.

A ``Number`` or ``Number?`` binding can hold an instance of a class that
implements ``Number``. After ``value is Amount`` succeeds, you can read
its public fields and update mutable ones through ``value``. A successful test
against another interface lets you call its methods. Reassigning the
binding ends that access. See the `Number type tests
<../../../Compiler/Tests/Frontend/Driver/number-type-tests.co>`_.

Default equality
----------------

Converting an integer to ``bool`` produces
``false`` (0) for zero and ``true`` (1) for every positive or negative
nonzero value. A boolean binding, parameter, or return value accepts this
conversion. For example, ``bool ready = 0`` stores ``false``. A cast such as
``count -> bool`` makes the conversion explicit in a condition.

Built-in ``==`` and ``!=`` between a boolean and an integer convert the
integer to ``bool`` on either side. Thus ``false == 1`` is false,
``true == -2`` is true, and ``0 == false`` is true. A nullable value
preserves its absence through conversion.

Two values of the same struct type, including its type arguments, compare
field by field by default. Cloth evaluates the left operand once, then the
right operand once. It visits all stored fields, including private fields,
in declaration order and stops at the first pair for which ``==`` is false.
Two values of the same empty struct type compare equal.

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
See the `runnable struct comparisons <../../../Compiler/Tests/Frontend/Driver/struct-default-equality.co>`_.

For direct ``!=``, an applicable inequality overload takes precedence.
Otherwise Cloth negates ``==``, including field-by-field equality.
Two absent nullable values compare equal. If only one is present, they
compare unequal. Two present values use their payloads' equality rule.
Enums have built-in equality by case tag. Two ``typeinfo`` values compare
equal when they describe the same type. Function values cannot be compared
with ``==`` or ``!=``.

When two base-class or interface references use logical equality, the
concrete left receiver can supply a public comparison for the peer.
The most specific applicable overload wins. If the peer satisfies two
equally specific overloads, the runtime reports an ambiguous comparison
before calling either body. If no applicable comparison exists, the
references compare by identity.
The built-in identity operator ``===`` compares class and interface references.
The `equality example <../../../Compiler/Tests/Frontend/Driver/Inputs/equality-dispatch.co>`_
compares two distinct objects with the same stored value through an
interface and uses the same rule for array elements.

When both ``Number`` values hold class instances, the same dispatch rules
apply. For example, two distinct instances of ``Amount`` can compare equal
by their stored value through ``Number`` or as elements of ``Number[]``.
A class instance compares unequal to a boxed primitive. Two boxed
primitives use their concrete type and value. See the
`Number comparison example <../../../Compiler/Tests/Frontend/Driver/number-class-equality.co>`_.

Array equality
--------------

Arrays compare structurally with ``==`` and ``!=``. The array rank, internal
nullable positions, and element type must match. Declared extents may
differ. Array inequality negates array equality. Each pair of struct
elements uses its ``==`` overload or the field-by-field default.

Both operands are evaluated once, from left to right. If the arrays
themselves are nullable, two absent arrays compare equal. An absent
array compares unequal to any present array, including an empty array
or one containing only zeros. A plain array is always present. The
`nullable array comparison example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-fixed-array-equality.co>`_
shows all four combinations of presence.

Two present arrays of different lengths compare unequal. For fixed-size
arrays this rule applies to every dimension, even when one is empty.
For example, present ``int[0][3]`` and ``int[0][4]`` arrays compare
unequal. When the dimensions match, comparison
visits cells in row order and stops at the first unequal pair. Empty
arrays of the same shape compare equal.

A growable rectangular array remembers its inner dimensions after
``clear()``. For example, clearing ``[[1, 2]]`` leaves a width of two.
A fresh ``int[][] rows = [];`` has an unknown width. Two unknown widths
match each other. An unknown width differs from every known width,
including zero. These rules also apply when all rows are absent.

An empty or all-null array literal in a comparison takes any missing
dimensions from the other operand. Thus ``rows == []`` tests whether
``rows`` is present and empty, even if its width is known. Comparing
with a stored array checks both shapes. See the
`empty array comparisons <../../../Compiler/Tests/Frontend/Driver/rectangular-empty-equality.co>`_.

One-dimensional growable and fixed-size arrays can compare equal when
their element type, length, and values match. Reserving more capacity leaves
equality intact. If the right operand changes the left array, the
comparison uses the left value captured before that change. See the
`growable array comparisons
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-traversal-values.co>`_.

In the `rectangular array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array-equality.co>`_,
a two-by-three array equals its copy until the last cell changes.
A three-by-two array holding the copy's six values in the same order
compares unequal to the copy.

For nullable elements, two absent values compare equal. If only one element
is present, the pair compares unequal. When both are present, their payloads
use the element type's equality rule. In the `nullable integer array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-nullable-equality.co>`_,
``[0, null]`` equals its copy. Swapping the positions of zero and null
makes the arrays unequal.
The same rule applies to growable cells, including nullable enums and
numeric ranges. See the `growable nullable comparisons
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-cell-values.co>`_.

For arrays of nullable rows, comparison tests each row's presence
before its cells. An absent row compares unequal to a present empty row
or a present row containing only zeros. Declared inner extents still
count when every row is absent. For example, present ``int[2]?[0]`` and
``int[2]?[2]`` arrays compare unequal even when both hold
``[null, null]``. See the `nullable row comparisons
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-array-row-values.co>`_.

Numeric range elements compare by start, end, and end inclusion. Changing
one element from ``13..15`` to ``13..=15`` makes the arrays unequal. In an
array with nullable range elements, ``null`` and the present empty range
``0..0`` also compare unequal. The `range array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-range-equality.co>`_
shows both cases.

Integer elements compare at their declared width. In the `65-bit example
<../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-equality.co>`_, a copy
initially compares equal. Setting the highest bit in the original's second
element makes the arrays unequal, and the program returns 42.

Boolean elements compare by truth value, characters by Unicode scalar value,
and enums with built-in equality by case tag. Distinct enum cases can carry
identical payloads and still compare unequal.

Floating-point elements compare at their stored precision. Positive and
negative zero compare equal at every width. An array containing NaN
compares unequal even to itself. See the `fixed-size
<../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-scalar-equality.co>`_ and
`growable floating-point examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-scalar-array-values.co>`_.
