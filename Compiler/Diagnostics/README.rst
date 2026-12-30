.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth diagnostics
=================

The `diagnostics module <src/api.co>`__ defines ``DiagnosticCode`` and the
functions the compiler calls to report errors. Both the compiler and the
runtime use the same `renderer <src/cde/render.c>`__.

* `Read a diagnostic <../../Documentation/compiler/driver/Diagnostics.rst>`__
* `Maintain codes, source labels and the renderer <../../Documentation/internals/diagnostics/index.rst>`__
