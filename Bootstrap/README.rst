.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Bootstrap lexer
===============

The `Cloth lexer <Frontend/src/lexer/lexer.co>`_ reads one UTF-8 ``.co`` or
``.clib`` file. It prints each lexeme, token type and source span, followed
by a count that includes the end-of-file token. It stops before parsing
or loading imports.

With `Shuttle <../Shuttle/README.rst>`_, the native Cloth compiler, its
runtime and Clang installed, run this from the repository root to scan
the lexer's own entry point.

.. code-block:: sh

   shuttle run Bootstrap -- Frontend/src/main.co

Shuttle runs the executable in ``Bootstrap/``. To read a file elsewhere,
pass an absolute path or a path relative to that directory. For example,
``shuttle run Bootstrap -- ../Tests/Compiler/Driver/Inputs/println.co``
ends the table with ``Count: 27``.

The `driver <Frontend/src/main.co>`_ accepts either a path or ``--src PATH``.
Both print the table and return zero on success. Lines and UTF-8 byte
columns start at one. The end position is exclusive. A lexical error
writes a diagnostic to standard error and returns one without printing
a partial table.

For comparison with the `native lexer modes <../Documentation/compiler/Flags.rst#lexer-modes>`_,
use ``-L --src PATH`` to print the table or ``-l --src PATH`` to scan silently.
These explicit modes preserve the native success codes ``0xD00002`` and
``0xD00001`` respectively. Unix shells see 2 and 1.

The `regression test <../Tests/Compiler/Driver/bootstrap-lexer.test>`_
compares the two lexers' output, diagnostics and exit status. With the
`test dependencies <../Documentation/contributing/Testing.rst#test-dependencies>`_
installed, run it from the repository root.

.. code-block:: sh

   make test-file CASE=Tests/Compiler/Driver/bootstrap-lexer.test
