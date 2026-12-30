.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Code Style
==========

Follow the conventions of the module you edit. The compiler and standard
library use Cloth, the runtime uses C, and Shuttle uses Rust.

Compiler modules
----------------

Use four spaces for indentation in Cloth source. Start type names with an
uppercase letter. Use lower camel case for functions, fields and parameters.
Choose names that describe each value's role.

Keep exported module declarations in ``src/api.co`` and list dependencies in
``module.k``. Group related implementation files together, as in the
`expression parser
<../../Compiler/Frontend/src/parser/subs/expression_parser.co>`_.

Use the `token definitions <../../Compiler/Frontend/src/token/token.co>`_
for keyword and operator spellings. Preserve original source spans in
diagnostics even when lookup uses a normalized name. When adding syntax,
exercise it with a `parser fixture <../../Compiler/Tests/Frontend/Parser/precedence.co>`_
and check its behavior in the appropriate semantic and driver tests.

Group related bindings such as ``int width, height = 640, 480;``.
Start a separate declaration when the names serve unrelated purposes.
Leave a space after each comma and on each side of an assignment
operator. Keep the characters of an operator together, as in
``width, height ?:= 640, 480;``. See `grouped updates
<../language/bindings/MultipleAssignment.rst#grouped-updates>`_.

C interoperability
------------------

Use the public C headers for runtime declarations. For example, keep
the `array layout <../../Compiler/Runtime/include/cloth/array.h>`_ and its
`LLVM binding <../../Compiler/Backend/src/llvm/arrays.co>`_ in sync. Include
project headers as ``#include <cloth/array.h>``. Use tabs in standalone
C files and follow the repository's `formatting rules <../../.clang-format>`_.

Checking a patch
----------------

Run ``make test BOOTSTRAP_QUICK=1`` to exercise the compiler and Shuttle.
See the `testing guide <Testing.rst>`_ for narrower checks and the full
bootstrap comparison.

Use ``python3 scripts/clang_tidy_patch.py`` to check changed C sources and
the translation units that include changed headers. Pass ``--all`` for
all project C files. The script uses the `lint configuration <../../.clang-tidy>`_
and a compilation database, deriving one from Make when necessary. Use
``-p DIRECTORY`` to select an existing database. Review any changes made
with ``--fix`` before committing.

Comments
--------

Use comments to explain constraints, invariants, and decisions that
are hard to infer from the code. When documenting an interface with
Doxygen, describe the behavior and any inputs, results, or errors
that callers need to understand.

License headers
---------------

Put the SPDX comment on the first line and leave a blank line below it.

* Cloth, C and Rust sources and headers use
  ``// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception``.
* Makefiles and configuration files with hash comments use
  ``# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception``.
* reStructuredText pages use
  ``.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception``.

Read the license terms in `LICENSE <../../LICENSE>`_.

`Contributing to Cloth <index.rst>`__
