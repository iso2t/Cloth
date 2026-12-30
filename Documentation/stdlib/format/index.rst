.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Formatting a string
===================

Use ``std::format`` to build a string from a pattern and a sequence of values.
Each conversion starts with ``%`` and consumes the next argument. Write ``%%``
for a literal percent sign.

.. code-block:: text

   using std::format;

   fn<string> progress(int<12> count, float fraction) =
       std::format("%i samples at %.2f%%", [count, fraction * 100.0]);

The call ``progress(7, 0.125)`` returns ``"7 samples at 12.50%"``. The ``%i``
uses ``count``, ``%.2f`` prints the percentage with two decimal places and
``%%`` adds the percent sign without consuming an argument.

Pass values individually after the pattern, group different types in a list as
above or pass an array to supply its elements. Both fixed and growable arrays
work. To format an array as a single value, use ``"%s"`` with ``[items]``.

Conversions and flags
---------------------

* ``%i`` and ``%d`` format a decimal integer of any width or signedness.
  ``%u`` requires an unsigned integer. ``%b``, ``%o``, ``%x`` and ``%X``
  write binary, octal and hexadecimal digits. Negative integers keep their sign.
* ``%f`` writes fixed-point, ``%e`` writes scientific notation and ``%g``
  chooses a compact decimal representation. Uppercase forms are also
  available. Each accepts any Cloth float width. The default precision is
  six. In ``%.2f`` precision counts decimal places. In ``%.3g`` it counts
  significant digits.
* ``%s`` uses the same ``::str`` conversion as interpolation, including a
  user-defined formatter. ``%c`` writes one ``char``. A text field's width
  and string precision count Unicode scalars. For example, ``%-4.2s``
  formats ``"λ😀z"`` as ``"λ😀  "``.

An optional width sets a minimum field size. The ``-`` flag aligns left.
For numbers, ``0`` pads with zeros, ``+`` requests a sign and a space
reserves a sign position. ``#`` requests a base prefix for nondecimal
integers or the alternate floating-point form. Integer precision gives
the minimum number of digits. For example, ``%#08x`` formats 42 as
``0x00002a``.

When a pattern is checked
-------------------------

The compiler checks known patterns for syntax, argument count and type
compatibility. It recognizes concatenations of known strings, casts from
``string`` to ``string``, and immutable locals initialized with known text.
An ``if`` expression has a known pattern when every arm that can reach the
call yields the same known string. For example, the compiler checks
``if (true) "%i" else "%s"`` as ``"%i"``. The guard still runs once.

The compiler checks each specifier against the type the formatter
receives after argument conversion.
For example, ``std::format<bool>("%s", 2)`` returns ``"true"``, and using
``"%i"`` here produces a compile-time error. A dynamic pattern or array length
is checked at runtime. A type mismatch reports the argument position,
specifier and type.

`Standard library <../index.rst>`__
