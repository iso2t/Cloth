.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Running Cloth tests
===================

Start with the `build guide <Building.rst>`_. Run GNU Make
from the repository root. Use ``mingw32-make`` on Windows or ``gmake`` on macOS.

.. code-block:: console

   python3 -m pip install -r Compiler/Tests/Support/requirements-ci.txt
   make -j2 test BOOTSTRAP_QUICK=1

The quick suite builds the current compiler if necessary, then runs LLVM lit,
Shuttle's Cargo tests and the seed installer tests. Omit ``BOOTSTRAP_QUICK=1``
to include the two tests that recompile the compiler modules. Use
``make -j2 test-bootstrap`` for a fresh build, a byte-for-byte comparison of
two consecutive stages and the full suite.

.. list-table::
   :header-rows: 1

   * - Scope
     - Command
   * - One fixture
     - ``make test-file CASE=Compiler/Tests/Frontend/Parser/precedence.co``
   * - Frontend
     - ``make test-lexer test-parser test-semantic test-driver``
   * - Diagnostics
     - ``make test-diagnostics``
   * - All CLI and code generation fixtures
     - ``make lit-all``
   * - Shuttle integration
     - ``make test-shuttle``
   * - Offline seed tool tests
     - ``make test-seed``

The recursive driver fixture compares selected programs across compiler
stages. For a broader comparison, use the `bootstrap parity tool
<../../Compiler/Tests/Support/bootstrap_parity.py>`_. It compares LLVM IR,
assembly and objects for standalone driver examples. Pass ``--strict`` to
make output differences fail the comparison.

Checking semantic compatibility
-------------------------------

Run ``make test-parity`` to check every semantic example against the
expectations preserved from the previous compiler. By default it needs
only the current compiler. The first count shows how often the compiler
accepted or rejected a program as expected. The second count includes
the output checks below. A failure in either check makes the command fail.

Each ``*-cases.test`` file under `Frontend/Semantic
<../../Compiler/Tests/Frontend/Semantic/>`_ groups independent programs.
A blank line separates cases. ``EXPECT: OK`` requires a successful silent
check. ``EXPECT: C3144`` requires exit status 1, empty standard output and
a diagnostic starting with that code. The diagnostic must include the
source filename, a line number and a column number. The optional ``bare``
suffix selects an empty library directory.

One lit fixture can contain many programs. These counts refer to individual
programs. Matching the code and finding a source location still allows
differences in wording, coordinates, highlights and related labels. The
`diagnostic output tests
<../../Compiler/Tests/Frontend/Semantic/diagnostic-output.test>`_ use
FileCheck to verify those details for selected examples.

To compare the complete output of two builds, set ``PARITY_REFERENCE``
to the path of a saved compiler executable.

.. code-block:: console

   make test-parity PARITY_REFERENCE=/path/to/previous/cloth

Both compilers read the same temporary file and use the same standard
library setting for each example. The third count reports how often the
exit status, standard output and standard error match byte for byte.
A difference fails the command and prints the fixture name, case line
and either the exit statuses or a diff of the first differing stream.
The fixture expectations still apply when the two compilers agree.

Ordinary lit runs check the ``EXPECT`` examples. ``PENDING`` marks a
known difference that runs only with ``make test-parity``. For example,
the `storage reference cases
<../../Compiler/Tests/Frontend/Semantic/storage-reference-cases.test>`_
include pointer arguments to generic functions. When a fix produces
the expected result, change that example to ``EXPECT`` and rerun
``make test-semantic``. The CI summary lists the active and pending counts.

Test dependencies
-----------------

File-based tests require Python 3, lit 23.1.8 and LLVM FileCheck 23.1.8
on ``PATH``. Install the Python test dependencies with
``python -m pip install -r Compiler/Tests/Support/requirements-ci.txt``.
Use ``PYTHON``, ``LIT``, and ``FILECHECK``
to select specific executables. Each lit run uses a private directory
under ``BUILD_DIR/Tests/``, which defaults to ``build/Tests/``. A failed
run prints that directory and keeps its files. Successful runs clean it up.

The native output fixtures use ``llvm-as`` to assemble LLVM IR to bitcode,
``llc`` to compile bitcode, ``llvm-mc`` to assemble target code,
``llvm-readobj`` to inspect object files, and Make's ``CC`` to link them.
Use ``%llvm_as``, ``%llc``, ``%llvm_mc``, ``%llvm_readobj``, and ``%cc``
in lit directives. The LLVM tools come from the configured LLVM installation.
Add ``%runtime`` to the link command for programs that call Cloth runtime helpers.
Use ``%rt_archive`` to inspect the runtime archive with ``%llvm_readobj``.

On x86-64 Ubuntu, install ``libc6-dev-i386`` so Clang can compile the C
headers used by ``std::time`` during the 32-bit standard library check.
On Ubuntu 24.04, install ``gcc-multilib`` for the ``/usr/include/asm``
header link and ``gcc-14-multilib`` to link 32-bit programs with GCC 14.

Adding a fixture
----------------

Place a test in the directory for the behavior it checks. Lit discovers
``.co``, ``.clib``, and ``.test`` files. Write ``// RUN:`` in Cloth source
and ``# RUN:`` in a ``.test`` script. Put auxiliary source files in an
adjacent ``Inputs/`` directory. Lit discovers new fixtures automatically
under ``Compiler/Tests/``.

Use ``%cloth`` for the selected compiler, ``%filecheck`` to check output,
and ``%t`` for per-test scratch files. Quote paths in directives so they
work in checkouts containing spaces. The following directive accepts a
source file only when the compiler exits successfully with both streams
empty.

.. code-block:: text

   // RUN: %expect_exit --empty-stdout --empty-stderr 0 %cloth --src "%/s"

``%cloth`` expands to a command, which can include ``--target-bits``.
The `semantic case runner <../../Compiler/Tests/Support/semantic_cases.py>`_
accepts that option and forwards it to both compilers in a comparison.

Use ``%cloth_path`` when copying the executable or passing its path as
one argument to a helper. Pass ``%target_args`` separately when the
helper needs the selected target. It expands to nothing for the default
target. A helper that chooses its own widths can use ``%cloth_path``
with its own target options. See the
`relocated compiler <../../Compiler/Tests/Frontend/Driver/stdlib-path.test>`_.

Keep native compile, link, and execution commands unconditional. If a
program should also compile at the other pointer width, use one extra
command. In a host run, lit sets ``cross-target`` and ``%cross_bits`` when
the selected compiler's ``--print-target`` reports a second target.

.. code-block:: text

   // RUN: %if cross-target %{ %cloth --kind executable --src "%s" --target-bits %cross_bits --emit-object "%t.cross.o" %}
   // RUN: %cloth --kind executable --src "%s" --emit-object "%t.o"

For width-specific expectations, wrap the command and any reads of its
output in ``%if target-32 %{ ... %}`` or ``%if target-64 %{ ... %}``.

Pass the compiler's full status constant to ``%expect_exit``. The helper
handles the low eight bits visible on POSIX. For example, silent lexing
success and a compiler error both produce status ``1`` on Linux. Check
the expected streams or diagnostic along with that status.

Continuous integration
----------------------

The `Tests workflow <../../.github/workflows/tests.yml>`_ runs on Linux
x86-64 and ARM64, macOS ARM64 and Windows x86-64. Pull requests build one
stage from the latest verified release and run the quick suite. Pushes to
``master`` and manual runs verify the bootstrap and run every fixture.

Both Linux runners repeat the quick lit suite with the C runtime built under
UBSan, reusing the same compiler. They repeat it again with a separate ASan
and UBSan runtime.

In that last run, the `sanitizer model fixture
<../../Compiler/Tests/Frontend/Driver/sanitizer-model.test>`_ marks generated
Cloth IR for ASan instrumentation and compares deterministic array operations
against a Python list model. It checks bounds errors, stale visitors and
attempts to mutate an array during cleanup. Leak detection runs on successful
paths. Expected failure paths disable it because the runtime exits before
cleanup.

The x86-64 Linux job also runs the bit-slicing fixtures, the relocated
compiler and the semantic case runner with a 32-bit target. To repeat
that step after building the host compiler, run the following command
on a system that can run 32-bit x86 binaries.

.. code-block:: console

   LIT_OPTS='--filter=bit-slicing|stdlib-path[.]test|target-width[.]co' \
     make -j2 RUNTIME_TARGET_BITS=32 lit-all

Make builds the matching runtime and selects the same width for
``%cloth``, ``%cc``, ``%clang``, ``%llvm_mc`` and ``%native_bits``. This run skips
the extra ``cross-target`` commands already covered by the host suite.

On Linux, use the following command to run the sanitizer checks with
an existing ``build/cloth``.

.. code-block:: console

   CLOTH_SANITIZERS=1 ASAN_OPTIONS=detect_leaks=0:halt_on_error=1:exitcode=86 \
     UBSAN_OPTIONS=halt_on_error=1:exitcode=86 make -j2 CC=clang BUILD_DIR=build/asan \
     LIT_COMPILER=build/cloth BOOTSTRAP_QUICK=1 \
     CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer" \
     LDFLAGS=-fsanitize=address,undefined lit-all

The jobs retain logs, lit JSON, xUnit XML and failed fixture directories
for 14 days. ``LIT_OPTS`` accepts additional options, including
``--timeout=180 -D bootstrap_timeout=3600`` for separate ordinary and
recursive test limits.

Checking shard coverage
~~~~~~~~~~~~~~~~~~~~~~~

CI discovers all fixtures on each host. Lit reports fixtures whose platform
requirements do not match the runner as unsupported. To try two shards
locally, use the same compiler build, suite, and lexical order for all
three runs. The shard commands can run concurrently after the build finishes.

.. code-block:: console

   make test-build
   make lit-all LIT_OPTS="--order=lexical -o build/Tests/all.json"
   make lit-all LIT_OPTS="--order=lexical --num-shards=2 --run-shard=1 -o build/Tests/part-1.json"
   make lit-all LIT_OPTS="--order=lexical --num-shards=2 --run-shard=2 -o build/Tests/part-2.json"

Compare the ``name`` fields under ``tests`` in the JSON reports. Every
name in the complete run should occur exactly once across the two shard
reports. Each lit invocation creates its own scratch directory.

`Contributing to Cloth <index.rst>`__
