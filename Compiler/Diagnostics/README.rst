.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth diagnostics
=================

The `diagnostics module <src/api.co>`_ defines ``DiagnosticCode`` and
reports errors to standard error. Keep published identifiers stable
when changing a message and leave retired numbers reserved. The
`driver guide <../../Documentation/compiler/driver/Diagnostics.rst>`_
explains the output a user sees.

Labels refer to the original source. Lines and UTF-8 byte columns start
at one and the end of a span is exclusive. An identifier's normalized
spelling can differ in byte length from its token. Highlight the token's
original span. Put the location the reader should act on first, followed
by related sites such as the original declaration or an earlier use.

Each call to ``report`` owns a `native buffer <../Support/src/api.co>`_ for
its labels. Initialize every label before rendering. The renderer borrows
the captions from UTF-8 byte arrays and clears those pointers before the
arrays expire. Cloth releases the buffer when ``report`` returns.

The `C renderer <src/cde/render.c>`_ and `its interface <include/cde/render.h>`_
are shared with the `runtime <../Runtime/src/process_diagnostic.c>`_.
The runtime archive includes both the renderer and Musubi. Nonzero
``std::exit`` calls (``C5000``), failed preconditions (``C5001``) and failed
invariants (``C5002``) use source excerpts embedded by the compiler.
See `runtime guard diagnostics <../../Documentation/compiler/driver/Diagnostics.rst#failed-preconditions>`_. If the compiler
cannot render a source report, it still prints the error code and message.

Run ``make test-diagnostics`` to check `repeated imports
<../Tests/Diagnostics/repeated-import.test>`_. Run ``make test-lexer``
to check `UTF-8 labels <../Tests/Frontend/Lexer/unicode-diagnostic.co>`_.
