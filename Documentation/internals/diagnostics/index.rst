.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Diagnostic codes and source labels
==================================

The `diagnostics module <../../../Compiler/Diagnostics/src/api.co>`_
defines ``DiagnosticCode`` and writes diagnostics to standard error. Keep
the same code when changing a message. Reserve retired numbers so they
cannot acquire a second meaning. The `driver guide
<../../compiler/driver/Diagnostics.rst>`_ explains the output a user sees.

Source locations
----------------

Put the location the reader can act on first. For a duplicated argument,
highlight the second occurrence, then point back to the parameter
declaration.

Use the original token span for every label. Normalizing an identifier can
change its byte length. Lines and UTF-8 byte columns start at one, and the
end of a span is exclusive.

Rendering and ownership
-----------------------

Each call to ``report`` owns a `native buffer
<../../../Compiler/Support/src/api.co>`_ for its labels. Initialize every
label before rendering. The renderer borrows
the captions from UTF-8 byte arrays and clears those pointers before the
arrays expire. Cloth releases the buffer when ``report`` returns.

The compiler and `runtime <../../../Compiler/Runtime/src/process_diagnostic.c>`_
share a `C renderer <../../../Compiler/Diagnostics/src/cde/render.c>`_
and `its interface <../../../Compiler/Diagnostics/include/cde/render.h>`_.
The runtime archive includes both the renderer and Musubi. Nonzero
``std::exit`` calls (``C5000``), failed preconditions (``C5001``) and failed
invariants (``C5002``) use source excerpts embedded by the compiler.
See `runtime guard diagnostics
<../../compiler/driver/Diagnostics.rst#failed-preconditions>`_. If the compiler
cannot render a source report, it still prints the error code and message.

Checking labels
---------------

Run ``make test-diagnostics`` to check `repeated imports
<../../../Compiler/Tests/Diagnostics/repeated-import.test>`_. Run ``make test-lexer``
to check `UTF-8 labels <../../../Compiler/Tests/Frontend/Lexer/unicode-diagnostic.co>`_.

`Compiler internals <../index.rst>`__
