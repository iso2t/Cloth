.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Integers
========

``int`` is a signed 32-bit integer. Write ``int<N>`` or
``unsigned int<N>`` for a width from 1 through 65,536 bits. For example,
``int<12>`` ranges from -2048 through 2047 and ``unsigned int<12>``
ranges from 0 through 4095. Use ``int<12>::min`` or ``int<12>::max``
to name a limit directly.

An integer’s width counts the bits you can use. Its storage size counts whole
bytes. For example, ``int<12>::type::width`` is 12 and ``int<12>::size`` is 2.
The highest bit you can read or write is bit 11. The remaining four bits are
padding.

``isize`` and ``usize`` are the signed and unsigned integers whose width
matches the target pointer. A ``usize`` is 32 bits on a 32-bit target
and 64 bits on a 64-bit target. You can use constants of either type
as bit indices. You cannot slice a value of either type.
For target selection and storage size, see
`Target width <../../compiler/Flags.rst#target-width>`_
and `Integer storage layout <../../compiler/storage/Integers.rst>`_.

For overflow, division and shifts, see `Integer arithmetic
<../operators/Arithmetic.rst>`_. For binary, octal,
decimal and hexadecimal spellings, see `Literals <../lexical/Literals.rst>`_.

`Types <index.rst>`__
