.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Reading a line
==============

Import ``std::console`` and call ``std::input()`` to read one line. The result
is a ``string?``. A blank line gives you the empty string ``""``. End of input
and malformed UTF-8 both give you ``null``.

Use a `named match subject <../../language/control-flow/Match.rst#naming-the-subject>`_
to read one line and use it in both a guard and a greeting.

.. code-block:: text

   using std::console;

   fn<string> greeting() = std::input()... name {
       when null = "No input";
       when _ |name.isBlank()| = "Hello, guest!";
       when _ = #"Hello, {name}!";
   };

The first arm handles ``null``, so the guard can call ``name.isBlank()``
directly. A blank line or a line containing only whitespace gives the guest
greeting. For ``Ada``, the last arm produces ``Hello, Ada!``.

To display a prompt, pass a printable value to ``input``. For example,
``input(42)`` displays ``42``. Cloth formats the prompt once and flushes it
before reading. Both ``input()`` and ``input(null)`` read silently.

When reading from a file or pipe, LF and CRLF end a line. An embedded Ctrl-Z
(U+001A) is part of the text. If the last line has no newline, ``input``
returns that line and the next call returns ``null``.

`Console <index.rst>`__
