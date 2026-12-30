.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Constants
=========

A constant has a value the compiler can determine when it checks the
declaration. Write ``const Type NAME = expression;`` at file scope or inside
a class or struct. The initializer can refer to imported constants and to
constants declared later in the file.

.. code-block:: text

   pub const string VERSION = "1.0.0";

   pub typedef<class> Packet {
       pub const int HEADER_BYTES = WORD_BYTES ** 3;
       const int WORD_BYTES = 2;
   }

Here ``HEADER_BYTES`` is 8. Cloth evaluates ``WORD_BYTES`` first even though
it appears second. A cycle of dependencies causes ``C3151``.

If the code above is in ``Build.co``, another file can write
``using Build: VERSION, Packet;`` and read ``VERSION`` and
``Packet.HEADER_BYTES``. A type constant takes no space in an instance. Inside
``Packet`` you can use its short name, ``HEADER_BYTES``.

Constants accept concrete integer and floating-point types, ``bool``,
``char``, ``string``, `enums <../declarations/Enums.rst>`_, and
`numeric ranges <../operators/Membership.rst>`_.
Initializers can use literals, enum cases, other constants,
built-in arithmetic, comparisons, type tests, string concatenation, and
`size and limit queries <../objects/DataProviders.rst>`_.
An ``if`` expression can choose a constant for the compilation target.

.. code-block:: text

   const usize WORD_BITS = if (usize::size == 8) 64 else 32;
   const bool HAS_SIZE_TYPE = WORD_BITS is usize;

The compiler checks the types of all arms. It evaluates conditions in
order until one succeeds, then evaluates only the chosen arm. That arm
must supply a single constant expression.

The compiler reports integer arithmetic errors and non-finite floating-point
range endpoints only in expressions the initializer evaluates. This rule
also covers the right operand of ``&&`` and ``||``.

.. code-block:: text

   const bool READY = true || (1 % 0 == 0);
   const int VALUE = if (READY) 42 else 1 / 0;

``READY`` is true and ``VALUE`` is 42. Neither zero divisor is evaluated.
Change ``true`` to ``false`` and Cloth must evaluate ``1 % 0``, which causes
``C3050``. An unknown name or a type mismatch is still an error in a skipped
expression.

For a range constant, give ``Range<T>`` a concrete integer or floating-point
endpoint type. Both the range syntax and a brace initializer work.

.. code-block:: text

   const Range<int> VALUES = 13..16;
   const Range<int> CLOSED = {13, 15, true};
   const bool HAS_LAST = CLOSED.end is VALUES;

``HAS_LAST`` is true. You can read ``start``, ``end``, and ``inclusive`` in
other constants. The fields of a constant are read-only. Assign the range
to a mutable local to change a copy. See the `exported ranges
<../../../Compiler/Tests/Frontend/Driver/Inputs/constants/Bounds.co>`_ and the
`program that imports them <../../../Compiler/Tests/Frontend/Driver/Inputs/constants/ranges.co>`_.

Use an immutable local for a value you can calculate only at run time. For
example, ``string version := readVersion();`` calls ``readVersion`` once and
saves its result.

`Bindings <index.rst>`__
