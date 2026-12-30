.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Strings
=======

A ``string`` holds text. Double quotes delimit a string literal.
``""`` is a present string containing no characters. Use ``string?``
when a string can be absent.

.. code-block:: text

   fn<string> greeting(string name) = "Hello, " + name + "!";

The operator ``+`` concatenates strings. An interpolated string can
also include the value of an expression, as in ``#"Hello, {name}!"``.
See `String interpolation <../expressions/Interpolation.rst>`_ for
adjacent fragments and braces.

Use `string methods <../../stdlib/primitive/index.rst>`_
to inspect or search the text. To exchange bytes with a file or a
network connection, see `UTF-8 encoding and decoding
<../../stdlib/strings/index.rst#encoding-and-decoding-utf-8>`_.

`Types <index.rst>`__
