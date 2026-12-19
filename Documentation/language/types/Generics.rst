.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Generic types and functions
===========================

Declare a type parameter after the name of a function, method or type.
Here the two uses of ``T`` in ``twice`` give the parameter and the result
the same type. Passing an ``int<8>`` keeps the result eight bits wide.
The standard library prelude brings ``Number`` into scope.

.. code-block:: text

   fn<T> twice<T: Number>(T value) = value + value;
   fn<int<8>> narrow(int<8> value) = twice(value);

The `numeric bound example <../../../Compiler/Tests/Frontend/Semantic/generic-number.co>`_
also calls ``twice`` with unsigned integers, floats and a class that supplies ``+``.

The same function can be compiled to a native object for several types.
For example, ``twice<int<12>>(21)`` returns 42, and
``twice<unsigned int<8>>(150)`` returns 44 after eight-bit addition.
A class that implements the ``Number`` interface can supply
its own ``+`` for the same call. For a complete executable, see the
`linked specialization example <../../../Compiler/Tests/Frontend/Driver/Inputs/generic-specialization.co>`_.

Arguments and inference
-----------------------

A declaration such as ``typedef<struct> Pair<A, B> { pub A left, pub B right }``
can be used as ``Pair<int, bool>``. The arguments are ordered and form
part of the type's identity. An instance's fields and methods use those
actual arguments wherever the declaration uses ``A`` or ``B``.

A call can infer type arguments from its supplied values, including the
element type of an array or the arguments of an implemented interface.
Typed arguments establish a type before an untyped numeric literal is
checked against it. A lone ``null`` or empty array supplies too little
information to infer its payload or element type.

For a function or method call, a typed binding, assignment, return, or
function argument can fill in a type parameter that the call's inputs
leave open. For example, the standard library's ``parse`` returns ``T?``.
In ``int<8>? count = parse(text);``, the destination supplies ``T = int<8>``.
When the call has no expected result type, write ``parse<int<8>>(text)``.
A destination type alone cannot infer a class argument for a parameterless
constructor.

When a bound requires a present result, a nullable destination supplies
its payload type. For example, given a ``std::Random`` instance ``rng``,
``float<64>? sample = rng.nextFloat();`` infers ``T = float<64>`` and stores
the result in ``sample``. A type parameter that allows null can still
infer the full nullable type. See the
`random number examples <../../../Compiler/Tests/Frontend/Driver/stdlib-random.co>`_.

For a parameter bounded by ``int<_>``, ``unsigned int<_>``, or ``float<_>``,
numeric literals alone leave the width open. A compatible destination
can choose it. Given ``fn<T> keep<T: unsigned int<_>>(T n) = n;``,
``unsigned int<12> count = keep(42);`` uses 12 bits, while
``def count = keep(42);`` uses ``unsigned int``. A signed variable still
fails the unsigned bound. Literals must fit the chosen width.

The same rule applies inside arithmetic. In
``unsigned int<8> n = keep(40) + 2;``, both operands use eight bits.
With ``def n = keep(40) + 2;``, both use ``unsigned int``. A typed
operand can also supply the width on either side of the operator.

An enclosing call can supply the width to a nested call that would
otherwise use a default. In ``unsigned int<8> n = keep(keep(42));``,
both calls use eight bits. If ``sum`` takes two values of the same type
``T`` and ``x`` is an ``unsigned int<12>``, both ``sum(x, keep(2))`` and
``sum(keep(2), x)`` use 12 bits. The enclosing call can also supply the
width through an array or range literal. For example, given
``fn<T> first<T: unsigned int<_>>(T[] ns) = ns[0];``, the declaration
``unsigned int<8> n = first([keep(42)]);`` selects eight bits for both calls.
An explicit type argument or a typed input fixes the inner call's width.
See the `nested numeric calls
<../../../Compiler/Tests/Frontend/Driver/generic-numeric-widths.co>`_.

Write ``twice<int<8>>(1)`` to choose a type explicitly. Keep the opening
angle bracket next to the name and the closing one next to the call's
opening parenthesis. A matching ordinary overload takes precedence over
an inferred generic overload.

A default can refer to an earlier type parameter. In this example
``choose<bool>(true, false)`` uses the default ``U = bool``.
``choose<bool, _>(true, n)`` instead infers ``U`` from ``n``.

.. code-block:: text

   fn<U> choose<T, U = T>(T a, U b) = b;
   fn<int<8>> chooseByte(int<8> n) = choose<bool, _>(true, n);

An explicit list can omit trailing parameters that have defaults. Use
a written ``_`` for a position that needs inference. The same distinction
applies to constructor calls such as ``Box<bool, _>::new(...)`` when the
class supplies a matching constructor.

Bounds
------

A bound declares the operations a generic body can use. A class or
interface bound gives access to its visible members. Join requirements
with ``&``. A constructor bound such as ``T: new()`` allows ``T::new()`` and
requires a matching accessible constructor on the supplied type.
For example, ``fn<T> make<T: new()>() = T::new();`` can construct any class
that meets that requirement.

When a generic body calls a constructor through its bound, argument names
and omitted defaults come from the bound. The selected concrete constructor
receives those values even if its own parameters have different names or defaults.

Two values of the same type parameter can use ``==`` and ``!=`` directly.
The concrete type determines how they compare. For example,
``same(7, 7)`` uses integer equality, and ``same("a", "b")`` uses string
equality.

.. code-block:: text

   fn<bool> same<T>(T a, T b) = a == b;

For a struct, ``same`` uses an applicable public overload or compares the
stored fields. The rule also works for ``T?`` and ``T[]`` through the usual
nullable and array comparisons. If the concrete type has no usable
comparison, specializing the generic reports an error. See the
`equality rules <../expressions/Operators.rst#default-equality>`_.

The explicit ``T: operator ==`` bound still requires a usable public
comparison when the type argument is supplied, even if the body never
compares two values. Built-in and default struct equality both satisfy
the bound. An argument that fails it receives ``C3135``.

The standard library's ``Number`` admits signed and unsigned integers,
``isize``, ``usize``, and floating-point types. A class can explicitly implement
it and supply operators. ``twice<bool>(true)`` fails the bound with ``C3135``.
A separate interface also named ``Number`` has ordinary interface rules.

Use ``T: int<_>`` for arithmetic that requires a signed integer. It accepts
``int``, ``int<N>`` at any supported width, and the target-sized ``isize``.
Within the function, ``T::min`` and ``T::max`` describe the chosen type.

Use ``T: unsigned int<_>`` for ``unsigned int``, ``unsigned int<N>``, or
``usize``. For example, the following function shifts in zeros and
keeps the input width.

.. code-block:: text

   fn<T> unsignedRight<T: unsigned int<_>>(T n, int bit) = n >> bit;

In the `bitwise example <../../../Compiler/Tests/Frontend/Driver/integer-bitwise.co>`_,
``unsignedRight(unsigned int<97>::max, 96)`` returns 1.

Use ``T: float<_>`` for ``float<16>``, ``float`` (also written ``float<32>``),
or ``float<64>``. In the following function, ``0.5`` takes the precision
of ``T``.

.. code-block:: text

   fn<T> addHalf<T: float<_>>(T n) = n + 0.5;

All three numeric width bounds allow ``operator ==`` alongside them.
See the `numeric width examples <../../../Compiler/Tests/Frontend/Driver/generic-numeric-widths.co>`_.

Nullable and array bounds describe the whole type argument. With
``T: Number?``, ``int?`` qualifies and ``int`` does not. Inside the body,
checking a value of ``T`` for ``null`` makes its numeric payload available.
With ``T: Number[]``, an open ``float[]`` qualifies. A fixed ``int[2]`` has
a different outer extent and fails that bound.

The compiler checks generic declarations even when they have no caller.
A recursive call with the same type arguments can reuse the instance.
Repeatedly growing the arguments, as in ``grow<T[]>()`` inside ``grow<T>``,
can exceed the dependency limit. See the `expanding recursion example
<../../../Compiler/Tests/Frontend/Semantic/generic-expansion.co>`_ and the
`inference and constructor-bound tests
<../../../Compiler/Tests/Frontend/Driver/generic-specialization.test>`_.
