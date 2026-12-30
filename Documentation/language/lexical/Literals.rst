.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Literals
========

A literal represents a value directly in the source. For example, ``true`` and
``false`` are the two boolean literals. The literal ``null`` represents an
absent value. The surrounding code must determine its type.

Numbers
-------

Write ``42`` in decimal, ``0b101010`` in binary, ``0o52`` in octal or ``0x2a``
in hexadecimal. Use underscores between digits, as in ``65_535``. Write
a minus sign before the literal to negate it. Decimal literals accept every
Unicode character for which ``isDigit()`` returns true. For example, ``𝟜𝟚``
has the value ``42``. Prefixed bases use ASCII digits and hexadecimal letters.

A decimal literal with a fractional part (``1.25``) or an exponent (``42e2``)
denotes a floating-point number. In an exponent, write ``e`` or ``E``, an
optional sign, then one or more decimal digits. For example, ``42e2`` means
``4200.0`` and ``1.25E-3`` means ``0.00125``. You can separate exponent digits
with underscores, as in ``1e1_0``.

A decimal suffix ``f`` or ``F`` selects floating point, and ``i`` or ``I`` marks an
integer. For example, ``42f`` is floating point and ``42i`` is an integer.
Only a floating suffix can follow a decimal point or exponent.
A literal takes its width from its numeric context when it fits. See
`Primitive and nullable types <../types/Integers.rst>`_.

Characters and strings
----------------------

Single quotes enclose one Unicode scalar, as in ``'λ'``. Double quotes enclose
a string on one line. In either form, ``\n``, ``\r``, ``\t`` and ``\0`` represent
newline, carriage return, tab and NUL. Use ``\\`` for a backslash, ``\"`` for
a double quote and ``\'`` for a single quote.

Triple double quotes enclose raw text, including newlines and backslashes.
Thus ``"""a\nb"""`` contains a backslash followed by the letter ``n``.

See `Interpolation <../expressions/Interpolation.rst>`_ for embedded
expressions and adjacent string fragments.

`Lexical <index.rst>`__
