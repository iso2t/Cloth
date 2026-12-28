.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Source files and literals
=========================

A Cloth source file contains header imports followed by declarations.
Functions, types, and `compile-time constants <Visibility.rst#file-and-type-constants>`_
can appear at file scope or inside `namespace blocks <Namespaces.rst#namespace-blocks>`_.
For example, this file defines a function that formats a count.

.. code-block:: text

   fn<string> label(int count) = #"count = {count}";

Save it as ``label.co`` and run ``cloth --src label.co`` to check it. A file
containing only declarations can be checked on its own. The compiler also
reads ``.clib`` files. For an executable entry point, see `Program kind
<../../compiler/Flags.rst#program-kind>`_.

Names and statement boundaries
------------------------------

Source text is UTF-8. Names are case-sensitive and can contain Unicode
letters, combining marks and digits according to the `identifier rules
<Visibility.rst>`_. A lone ``_`` can discard a result, request type
inference, or receive the input to a `pipeline stage
<../expressions/Pipelines.rst>`_. In ``when _`` it matches any input.
To read the matched value, `name the subject
<../statements/ControlFlow.rst#naming-the-subject>`_.
Words such as ``fn``, ``pub`` and ``return`` are reserved. The words
``auto``, ``intrinsic``, ``namespace`` and ``when`` have special meanings
in particular contexts and can also be ordinary identifiers.

End each binding, assignment, update, expression statement, or jump with
a semicolon, including the last one before ``}``. Imports and declarations
with an ``=`` body also take a semicolon. A braced pipeline used as a
statement ends with ``};``, as in ``value { |> print(_) };``.

Braced functions, types, ``if``, ``while`` and ``for`` statements and
standalone `matches <../statements/ControlFlow.rst#match-expressions-and-statements>`_
end at their closing brace. Each ``when`` arm inside a match ends with
a semicolon, including an arm with a block body.
For example, ``fn stop() { return; }`` and ``fn stop() = return;`` both
define a function that returns immediately.

LF, CRLF, and a lone CR each count as one newline.
Wherever the grammar accepts a space, it also accepts a newline. An import
can wrap before its colon, and an expression can continue onto the next
line. In a generic call such as ``first<int>(x)``, keep the name next to
``<`` and the closing ``>`` next to ``(``.

``//`` starts a comment that ends at the newline. Place a statement's
terminator before a trailing line comment. A block comment starts with
``/*`` and ends at the first ``*/``.

Numbers
-------

Write ``42`` in decimal, ``0b101010`` in binary, ``0o52`` in octal or ``0x2a``
in hexadecimal. Use underscores between digits, as in ``65_535``. Write
a minus sign before the literal to negate it. Decimal literals accept every
Unicode character for which ``isDigit()`` returns true. For example, ``𝟜𝟚``
has the value ``42``. Prefixed bases use ASCII digits and hexadecimal letters.

A decimal point followed by digits makes a floating literal, as in ``1.25``.
An exponent also makes a decimal literal floating point. Write ``e`` or
``E``, an optional ``+`` or ``-``, and one or more decimal digits.
For example, ``42e2`` means ``4200.0`` and ``1.25E-3`` means ``0.00125``.
Underscores can separate exponent digits, as in ``1e1_0``.

A decimal suffix ``f`` or ``F`` selects floating point, and ``i`` or ``I`` marks an
integer. For example, ``42f`` is floating point and ``42i`` is an integer.
Only a floating suffix can follow a decimal point or exponent.
A literal takes its width from its numeric context when it fits. See
`Primitive and nullable types <../types/Types.rst#numeric-types>`_.

Characters and strings
----------------------

Single quotes enclose one Unicode scalar, as in ``'λ'``. Double quotes enclose
a string on one line. In either form, ``\n``, ``\r``, ``\t`` and ``\0`` represent
newline, carriage return, tab and NUL. Use ``\\`` for a backslash, ``\"`` for
a double quote and ``\'`` for a single quote.

Triple double quotes enclose raw text, including newlines and backslashes.
Thus ``"""a\nb"""`` contains a backslash followed by the letter ``n``.
An interpolated string starts with ``#"``. Each pair of braces encloses a
Cloth expression. Double a brace in the surrounding text to include it
literally. In ``#"{{{count}}}"``, the formatted count has a brace on each
side. For formatting a user-defined value, see `Data providers
<../expressions/Access.rst#data-providers>`_. Use `std::format
<../expressions/Builtins.rst#formatting-a-string>`_ for precision and field widths.

Adjacent string literals form one string. Spaces, line breaks, and comments
between the fragments add no text. A double-quoted fragment immediately
following an interpolated fragment continues the interpolation. For example,
this function returns ``Hello Ada! It is Thursday.`` for ``"Ada"`` and
``"Thursday"``.

.. code-block:: text

   fn<string> greeting(string name, string day) =
       #"Hello {name}! "
       "It is {day}.";

A raw fragment keeps its braces and backslashes literally. A comma starts
a new argument with its own quoting rules. To concatenate string expressions,
use ``+``, as in ``"Hello " + name``. See the
`runnable string example <../../../Compiler/Tests/Frontend/Driver/adjacent-strings.co>`_.

The `lexer examples <../../../Compiler/Tests/Frontend/Lexer/lexer-modes.co>`_
cover escapes and interpolation delimiters. To inspect a file's tokens
and source positions, use `lexer mode <../../compiler/Flags.rst#lexer-modes>`_.
