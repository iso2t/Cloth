.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Running Cloth tests
===================

Run these GNU Make targets from the repository root. Use ``mingw32-make``
on Windows with MinGW. LLVM lit runs source-file and CLI regressions.
GoogleTest checks compiler data structures through their C++ interfaces.

.. list-table::
   :header-rows: 1

   * - Scope
     - Command
   * - One fixture
     - ``make test-file CASE=Tests/Compiler/Driver/source-path.test``
   * - One C++ test
     - ``make test-unit CASE=ParserPrecedence.PowerBindsBeforeUnaryMinus``
   * - Driver
     - ``make test-driver``
   * - Lexer
     - ``make test-lexer``
   * - Parser
     - ``make test-parser``
   * - Diagnostics
     - ``make test-diagnostics``
   * - All C++ tests
     - ``make test-unit``
   * - Shuttle project builds and linking
     - ``make test-shuttle``
   * - Pull request checks with the release seed
     - ``make -j2 test-bootstrap BOOTSTRAP_QUICK=1``
   * - Self-hosted compiler and Shuttle
     - ``make -j2 test-bootstrap``
   * - Whole suite
     - ``make test``

The full suite also requires Rust with Cargo and a C linker for the host.
Shuttle's tests link separately built libraries and run a Stdlib consumer
with the packaged native runtime. Use ``SHUTTLE_TEST_TARGET_BITS=32``
with a matching C linker and a built 32-bit archive to exercise that
width. See `target and tool selection <../../Shuttle/README.rst#target-and-tool-selection>`_.

For ``test-bootstrap``, `install the pinned release seed
<../../Bootstrap/README.rst#install-the-first-seed>`_ once. By default,
Make builds the compiler twice, compares the executables, and runs all lit
fixtures and Shuttle tests with the verified compiler. ``BOOTSTRAP_QUICK=1``
builds the compiler once and skips the two bootstrap fixtures listed below.
The C++ unit tests run under ``make test``.

The lexer and diagnostics targets run both kinds of tests. The driver
target runs CLI fixtures. The parser target runs C++ assertions on the
syntax tree. Pass ``-k`` to Make to continue running independent suites
after a failure.

Test dependencies
-----------------

File-based tests require Python 3, LLVM lit (``llvm-lit`` or ``lit``),
and LLVM FileCheck on ``PATH``. Use ``PYTHON``, ``LIT``, and ``FILECHECK``
to select specific executables. Each lit run uses a private directory
under ``BUILD_DIR/Tests/``, which defaults to ``build/Tests/``. A failed
run prints that directory and keeps its files. Successful runs clean it up.

The native output fixtures use ``llvm-as`` to assemble LLVM IR to bitcode,
``llc`` to compile bitcode, ``llvm-mc`` to assemble target code,
``llvm-readobj`` to inspect object files, and Make's ``CC`` to link them.
Use ``%llvm_as``, ``%llc``, ``%llvm_mc``, ``%llvm_readobj``, and ``%cc``
in lit directives. The LLVM tools come from the configured LLVM installation.
Add ``%runtime`` to the link command for programs that call Cloth runtime helpers.

On x86-64 Ubuntu, install ``libc6-dev-i386`` so Clang can compile the C
headers used by ``std::time`` during the 32-bit standard library check.

The first native test build uses Python to fetch GoogleTest 1.18.0,
verifies its SHA-256 digest, and caches the source under
``BUILD_DIR/Tests/deps/``. For an offline build, set ``GTEST_ARCHIVE`` to
a local copy of the official release tarball. Make compiles GoogleTest
with Cloth's C++ compiler and flags and links the test executable against
the production objects, excluding the CLI entry point. An ordinary
``make`` builds Cloth independently of these test dependencies.
See the `GoogleTest release <https://github.com/google/googletest/releases/tag/v1.18.0>`_.

Adding a C++ test
-----------------

Put a ``.cpp`` file in ``Unit/`` under the owning area and list it in
``unit_sources`` in ``Tests/Makefile``. Start the GoogleTest suite name
with ``Lexer``, ``Parser``, or ``Diagnostics`` so the area target selects
it. For example, ``ParserPrecedence.PowerBindsBeforeUnaryMinus`` parses
``-2 ** 2`` and checks that unary minus wraps the power expression.

Use the reported ``Suite.Case`` name with ``make test-unit CASE=...`` to
rerun a failure. GoogleTest filters such as ``CASE=ParserPrecedence.*``
also work. A filter that selects zero tests exits with an error. Run
``build/Tests/cloth-unit --gtest_list_tests`` to list names after a build
(use ``cloth-unit.exe`` on Windows).

Adding a fixture
----------------

Place a test in the directory for the behavior it checks. Lit discovers
``.co``, ``.clib``, and ``.test`` files. Write ``// RUN:`` in Cloth source
and ``# RUN:`` in a ``.test`` script. Put auxiliary source files in an
adjacent ``Inputs/`` directory. Lit discovers new fixtures automatically
under its registered areas. When adding the first fixture to a native-only
area, register that directory in ``Tests/Makefile`` for the area target.

Use ``%cloth`` for the selected compiler, ``%filecheck`` to check output,
and ``%t`` for per-test scratch files. Quote paths in directives so they
work in checkouts containing spaces. The following directive accepts a
source file only when the compiler exits successfully with both streams
empty.

.. code-block:: text

   // RUN: %expect_exit --empty-stdout --empty-stderr 0 %cloth --src "%/s"

Keep native compile, link, and execution commands unconditional. For an
explicit-width backend check, wrap the command and any reads of its output
in ``%if target-32 %{ ... %}`` or ``%if target-64 %{ ... %}``. Lit gets the
available widths from the selected compiler's ``--print-target`` output.

Pass the compiler's full status constant to ``%expect_exit``. The helper
handles the low eight bits visible on POSIX. For example, silent lexing
success and a compiler error both produce status ``1`` on Linux. Check
the expected streams or diagnostic along with that status.

Continuous integration
----------------------

The `Tests workflow <../../.github/workflows/tests.yml>`_ runs on Ubuntu
24.04 (x64 and ARM64) with GCC, macOS 15 (Apple silicon) with Homebrew GCC,
and Windows Server 2025 (x64) with MinGW.

Pull requests run the seed verification tests, install the pinned release
in a clean checkout and run ``make -j2 -k test-bootstrap BOOTSTRAP_QUICK=1``.
A new push to the same pull request cancels its previous run. Branch pushes
only trigger a separate run on ``master``.

Pushes to ``master`` and manual runs of **Tests** run the full two-stage
``test-bootstrap`` target and the C++ reference jobs. The release builds
allow 180 seconds per lit fixture and one hour for each bootstrap fixture.
The ``bootstrap-results-<runner-label>-<attempt>`` artifact retains the
build and test log, lit reports and failed run directories for 14 days.

Each reference job builds the compiler and unit-test executable with
``make -j2 test-build``, then runs ``make -k test``. On macOS, CI uses
``gmake`` and targets
``arm64-apple-macosx15.0.0`` so Cloth and Clang use the same triple
for C interop. On Windows, Make reserves 16 MiB of stack for the compiler,
the native test executable, and the bootstrap tests that link LLVM.
Backend tests exercise both pointer widths on x86 and the native width
on ARM64.

Both Ubuntu reference jobs also build the compiler in ``build/ubsan`` with
UndefinedBehaviorSanitizer enabled for C and C++ and rerun the CLI
fixtures. A sanitizer finding fails the fixture even when it expects a
Cloth diagnostic. A failure on one runner leaves the other jobs running.

The reference jobs run lit with two workers and a 60-second timeout per fixture.
Two fixtures get 15 minutes each in both runs because lit times the build
and all the comparisons together. ``Backend/bootstrap-llvm.test`` builds
the LLVM backend and compares IR, assembly, and object files.
``Compiler/Driver/bootstrap-lexer.test`` builds the self-hosted compiler,
rebuilds its libraries, and compares its output with the C++ compiler's
output. To use the same limits locally,
install ``lit`` and ``psutil`` from ``Tests/Support/requirements-ci.txt``
and run the following command.

.. code-block:: console

   make lit-all LIT_OPTS="-j2 --order=lexical --timeout=60 -D bootstrap_timeout=900"

The job summary shows each runner's executed count, elapsed time, result
codes, and slowest case. A missing report or a runner with zero executed
cases fails the job. The ``test-results-<runner-label>-<attempt>``
artifact retains the build and test logs, lit JSON and xUnit results,
GoogleTest XML, and any failed lit run directories for 14 days. To rerun
a lit failure, prefix the path after ``Cloth ::`` with ``Tests/`` and pass
it to ``test-file``.
Use GoogleTest's ``Suite.Case`` name with ``test-unit``.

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

To include native tests in the trial, use ``make test`` and set
``GTEST_TOTAL_SHARDS=2`` on both workers. Pair lit shard 1 with
``GTEST_SHARD_INDEX=0`` and lit shard 2 with ``GTEST_SHARD_INDEX=1``.
Give each run its own ``GTEST_OUTPUT=xml:<path>`` and compare the
``classname`` and ``name`` pairs of executed cases against the unsharded
GoogleTest report.
