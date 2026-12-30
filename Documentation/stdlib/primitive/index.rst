.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Methods on strings, characters and booleans
===========================================

You can call methods on ``string``, ``char`` and ``bool`` values without an
import. For example, to test the first character of a name, check for an
empty string before calling ``charAt(0)``.

.. code-block:: text

   fn<bool> startsWithLetter(string name) =
       !name.isEmpty() && name.charAt(0).isLetter();

For an empty string, ``&&`` skips the second test. For ``"é"``, the first
and only character is a letter. Indices count Unicode scalar values. A
combining mark occupies a separate position from its base letter.

Characters and booleans
-----------------------

Call ``toInt()`` on a ``char`` to get its Unicode code point. On a
``bool``, the method returns 1 for ``true`` and 0 for ``false``.

A ``char`` supplies the boolean tests ``isWhitespace()``, ``isLetter()``,
``isDigit()``, ``isLetterOrDigit()``, ``isUpperCase()`` and ``isLowerCase()``.
Both ``char`` and ``string`` supply ``toUpperCase()`` and ``toLowerCase()``.
They use Unicode simple case mappings and return the same type as the
receiver.

Searching and transforming strings
----------------------------------

``isEmpty()`` and ``isBlank()``
   Both return ``bool``. An empty string passes both tests. A string of
   spaces is blank but has a nonzero length. Each character must pass
   ``isWhitespace()`` for the string to be blank.
``contains(text)``, ``startsWith(text)`` and ``endsWith(text)``
   Test whether the string contains, begins with or ends with ``text``.
   Each takes a ``string`` and returns ``bool``.
``indexOf(text)`` and ``lastIndexOf(text)``
   Return the first or last starting position of ``text`` as a ``usize?``.
   If the search fails, the result is ``null``.
``charAt(index)`` and ``substring(a, b)``
   Read a ``char`` at a ``usize`` index or take a ``string`` from ``a`` up to
   but excluding ``b``. Both bounds are ``usize``. An invalid index or
   invalid substring bounds cause a runtime error.
``toChars()`` and ``split(separator)``
   Convert to a ``char[]`` or split at a ``char`` or ``string`` separator
   to get a ``string[]``. An empty separator splits before the first
   scalar, between adjacent scalars and after the last.
``replace(old, new)`` and ``replaceFirst(old, new)``
   Replace non-overlapping matches from left to right or replace only
   the first match. Arguments and results are strings. With an empty
   ``old``, ``replace`` inserts ``new`` at every position where an empty
   separator would split the text. ``replaceFirst`` inserts it at the
   beginning. If ``old`` is absent, ``replace`` returns the original string
   without allocating.
``removePrefix(text)`` and ``removeSuffix(text)``
   Remove a matching ``string`` from the start or end. If there is no
   match, the result is the original string.
``trimStart()``, ``trimEnd()`` and ``trim()``
   Remove leading whitespace, trailing whitespace or both. All three
   use the same Unicode test as ``isWhitespace()`` on a character.

Storage and formatting
----------------------

Strings share immutable UTF-8 storage. In native code a nonempty substring
or trimmed result keeps the original bytes alive after the source variable
is reassigned or leaves scope. The runtime frees dynamically produced bytes
when their last reference is released.

The ``String``, ``Char`` and ``Bool`` declarations in ``std/primitive.co``
supply these methods. In their signatures ``self`` means the corresponding
primitive type. Printing, interpolation and ``value::str`` all use the type's
formatter.

The ``::str`` formatter produces ``"true"`` or ``"false"`` for a boolean,
a one-scalar string for a character and the original text for a string.

See `member access <../../language/expressions/MemberAccess.rst>`__
for nullable receivers and `UTF-8 <../strings/index.rst>`__ for converting
between strings and byte arrays.

`Standard library <../index.rst>`__
