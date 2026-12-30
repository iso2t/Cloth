.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Compiler internals
==================

The driver checks options and loads source files. The frontend resolves
declarations and checks bodies. The backend consumes the checked program
and produces LLVM IR, assembly or an object for the selected target.

Compiler stages
---------------

* `Frontend <frontend/index.rst>`__ — Scanning, parsing and semantic checks.
* `Backend <backend/index.rst>`__ — Target layout, lowering and object emission.
* `Diagnostics <diagnostics/index.rst>`__ — Stable codes, labels and source excerpts.
* `Runtime and native support <runtime/index.rst>`__ — C contracts and temporary storage.

`Cloth documentation <../index.rst>`__
