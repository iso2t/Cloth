.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type argument inference
=======================

Cloth can often infer a type argument from the values you pass. It can use
the element type of an array, for example, or the type arguments of an
interface that a class implements. Typed arguments take precedence over
numeric literals. A bare ``null`` or ``[]`` alone gives Cloth too little
information to choose the missing type.

Inference from a result
-----------------------

The library function ``parse`` returns ``T?``. In
``int<8>? count = parse(text);`` the destination tells Cloth that ``T`` is
``int<8>``. Without an expected result type, write ``parse<int<8>>(text)``.

The expected type can come from a declaration, an assignment, a return or an
argument to an enclosing function or method. A parameterless constructor
still needs the class’s type arguments explicitly if there is no other way
to infer them.

When a bound requires a present result, a nullable destination supplies
its payload type. For example, given a ``std::Random`` instance ``rng``,
``float<64>? sample = rng.nextFloat();`` infers ``T = float<64>`` and stores
the result in ``sample``. A type parameter that allows null can still
infer the full nullable type.

Choosing a numeric width
------------------------

Consider ``fn<T> keep<T: unsigned int<_>>(T n) = n;``. In
``unsigned int<12> count = keep(42);``, the literal fits in 12 bits and the
destination chooses that width. In ``def count = keep(42);`` the result has
the default type ``unsigned int``.

This rule applies to bounds of ``int<_>``, ``unsigned int<_>`` and
``float<_>``. A literal must fit the chosen width. Passing a signed variable
to ``keep`` still fails its unsigned bound.

The same rule applies inside arithmetic. In
``unsigned int<8> n = keep(40) + 2;``, both operands use eight bits.
With ``def n = keep(40) + 2;``, both use ``unsigned int``. A typed
operand can also supply the width on either side of the operator.

An enclosing call can set the width of an inner call. For example, in
``unsigned int<8> n = keep(keep(42));`` both calls use eight bits. If ``sum``
takes two values of type ``T`` and ``x`` is an ``unsigned int<12>``, both
``sum(x, keep(2))`` and ``sum(keep(2), x)`` use 12 bits.

The expected width can also pass through an array or range literal. Given
``fn<T> first<T: unsigned int<_>>(T[] ns) =
ns[0];``, the declaration ``unsigned int<8> n = first([keep(42)]);`` selects
eight bits for both calls. An explicit type argument or a typed input fixes
the inner call’s width.

An ordinary overload can take precedence over a generic one. See
`Overload resolution <../functions/Overloading.rst>`_.

`Generics <index.rst>`__
