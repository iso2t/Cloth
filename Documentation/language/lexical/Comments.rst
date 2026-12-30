.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Comments
========

A line comment starts with ``//`` and continues to the end of the line. If
the comment follows a statement, put the semicolon before ``//``. Use ``/*
... */`` for a comment inside an expression or across several lines.

.. code-block:: text

   // A whole line can be a comment.
   fn<int> minutes(int hours) = hours /* hours to minutes */ * 60;

Block comments do not nest. The first ``*/`` ends the comment even if another
``/*`` appears inside it. Inside a string, ``"/*"`` and ``"//"`` are just
text.

`Lexical <index.rst>`__
