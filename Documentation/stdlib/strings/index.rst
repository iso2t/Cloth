.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Parsing integers and converting UTF-8
=====================================

Import ``std::strings`` to use ``std::parse``. The destination chooses the signed
integer type, or you can write it explicitly.

.. code-block:: text

   using std::strings;

   fn<int?> count(string text) = std::parse(text);
   fn<bool> fitsByte(string text) = std::parse<int<8>>(text) != null;

``parse`` accepts ASCII decimal digits with an optional leading ``+`` or
``-``. It returns ``null`` for empty input, a sign alone, whitespace, other
characters, or a value outside the destination's range. For example,
``parse<int<8>>("-128")`` succeeds and ``parse<int<8>>("128")`` returns
``null``. ``isize`` uses the selected target's width.

Encoding and decoding UTF-8
---------------------------

The same module converts between text and bytes. ``std::encodeUtf8(text)``
returns an ``unsigned int<8>[]``. An empty string produces an empty array. An
embedded ``\0`` contributes one zero byte, so ``std::encodeUtf8("A\0é")``
returns ``[0x41, 0x00, 0xC3, 0xA9]``.

Use ``std::decodeUtf8(bytes)`` to convert back to a ``string?``. Malformed
UTF-8 gives ``null``.

The result of encoding is an independent mutable array. The result of
decoding stays valid if you later change the bytes.

.. code-block:: text

   using std::strings;

   fn<bool> roundTrip(string text) =
       std::decodeUtf8(std::encodeUtf8(text)) == text;

For operations on strings themselves, see `string methods <../primitive/index.rst>`__.

`Standard library <../index.rst>`__
