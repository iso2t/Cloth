.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type parameter bounds
=====================

A bound limits which types a caller can pass and tells the generic body
which operations are available. A class or interface bound gives access to
the visible members of that type. Combine requirements with ``&``.

For example, ``fn<T> make<T: new()>() = T::new();`` can construct any class
with an accessible constructor that takes no arguments. The bound ``T: new()``
is what permits the call to ``T::new()``.

When a generic body calls a constructor through its bound, argument names
and omitted defaults come from the bound. The selected concrete constructor
receives those values even if its own parameters have different names or defaults.

Equality
--------

You can compare two values of the same type parameter with ``==`` or ``!=``.
The concrete type determines how they compare. For example, ``same(7, 7)``
uses integer equality and ``same("a", "b")`` uses string equality.

.. code-block:: text

   fn<bool> same<T>(T a, T b) = a == b;

For a struct, ``same`` uses an applicable public overload or compares the
stored fields. The rule also works for ``T?`` and ``T[]`` through the usual
nullable and array comparisons. If the concrete type has no usable
comparison, specializing the generic reports an error. See the
`equality rules <../operators/Equality.rst#default-equality>`_.

The explicit ``T: operator ==`` bound still requires a usable public
comparison when the type argument is supplied, even if the body never
compares two values. Built-in equality and generated equality for structs
and variants satisfy the bound. For a variant, every case must have
comparable fields unless the type supplies a suitable public operator.
An argument that fails the bound receives ``C3135``.

Numbers and widths
------------------

The `twice function <TypeParameters.rst>`__ uses the standard library’s
``Number`` bound. It accepts signed and unsigned integers, ``isize``,
``usize`` and floating-point types. A class can also implement ``Number`` and
define the necessary operators. ``twice<bool>(true)`` fails with ``C3135``. An
unrelated interface named ``Number`` follows ordinary interface rules.

Use ``T: int<_>`` for arithmetic that requires a signed integer. It accepts
``int``, ``int<N>`` at any supported width, and the target-sized ``isize``.
Within the function, ``T::min`` and ``T::max`` describe the chosen type.

Use ``T: unsigned int<_>`` for ``unsigned int``, ``unsigned int<N>`` or
``usize``. The shift below fills vacated bits with zeros and preserves the
input width.

.. code-block:: text

   fn<T> unsignedRight<T: unsigned int<_>>(T n, int bit) = n >> bit;

For example, ``unsignedRight(unsigned int<97>::max, 96)`` returns 1.

Use ``T: float<_>`` for any `floating-point width
<../types/FloatingPoint.rst>`_. In the following function, ``0.5``
takes the precision of ``T``.

.. code-block:: text

   fn<T> addHalf<T: float<_>>(T n) = n + 0.5;

All three numeric width bounds allow ``operator ==`` alongside them.

Nullable and array bounds
-------------------------

Bounds apply to the whole type argument. With ``T: Number?``, ``int?``
qualifies and ``int`` does not. After a successful check for a non-null value,
the body can use the contained number.

With ``T: Number[]``, a growable ``float[]`` qualifies. The fixed length of
``int[2]`` rules it out.

Recursive calls
---------------

Cloth checks a generic declaration even if nothing calls it. A recursive
call with the same type arguments can reuse the existing instance. A call
such as ``grow<T[]>()`` inside ``grow<T>`` creates an extra array dimension on
every step and can exceed the dependency limit.

`Generics <index.rst>`__
