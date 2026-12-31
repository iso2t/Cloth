.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Building Cloth from source
==========================

Build Cloth with GNU Make from the repository root. Cloth is written in Cloth,
so the first build needs a released compiler, called a *seed*. This checkout
uses `pipeline expressions <../language/expressions/Pipelines.rst>`_ and
requires the ``cloth-0.1.6`` seed or newer. Run ``make seed`` if your
installed seed is older.

A clean build installs the latest verified release seed, builds Shuttle
and the C runtime, then uses the seed to compile the
`Cloth compiler <../compiler/index.rst>`_. Subsequent builds reuse
the installed seed and rebuild changed inputs.

Toolchain
---------

Install Python 3.11 or newer, Rust with Cargo, GNU Make, a C11 compiler, a C++
linker driver for LLVM, Clang and the LLVM development files. For online
installation of signed seeds, install `GitHub CLI <https://cli.github.com/>`_
with ``gh attestation verify`` support.

Use LLVM, Clang and libclang **23.1.8** on every host. The
`SDK version <../../Compiler/Bootstrap/llvm-version.txt>`_ applies to
``llvm-config``, the development libraries, the C interop driver and the
LLVM test tools. Override the selected programs with ``CC``, ``CXX``,
``CLOTH_CLANG`` and ``LLVM_CONFIG``. If you are starting with the
``cloth-0.1.6`` release, also configure its
`starter dependencies <Bootstrap.rst#starting-with-cloth-0-1-6>`_.

* On Ubuntu 24.04 x86-64 or ARM64, enable the LLVM 23 repository for
  Noble from `apt.llvm.org <https://apt.llvm.org/>`_. With Rust and
  Cargo installed, run the following commands.

  .. code-block:: sh

     sudo apt install make python3 gcc-14 g++-14 llvm-23-dev llvm-23-tools clang-23 libclang-23-dev
     export PATH="$(llvm-config-23 --bindir):$PATH"
     export CC=gcc-14 CXX=g++-14
     make -j2
     make run

* On Apple Silicon, use Homebrew and the release seed's macOS 15
  deployment target.

  .. code-block:: sh

     brew install make gcc@14 llvm@23
     export PATH="$(brew --prefix llvm@23)/bin:$PATH"
     export CC=gcc-14 CXX=g++-14 MACOSX_DEPLOYMENT_TARGET=15.0
     gmake -j2 cloth_toolchain_triple=arm64-apple-macosx15.0.0

* On Windows x86-64, install GCC, Make and the LLVM and Clang 23.1.8
  packages for MSYS2 UCRT64. Put ``ucrt64\bin`` first on ``PATH`` so the
  compiler can load its DLLs. From PowerShell, run ``mingw32-make -j2``
  followed by ``mingw32-make run``.

See the `CI setup <../../.github/actions/cloth-toolchain/action.yml>`_
for the exact tools used on each runner. For a local seed or a previously
downloaded archive, see `installing a seed offline
<Bootstrap.rst#install-a-seed-offline>`_.

Using the build
---------------

Make writes ``build/cloth`` or ``build/cloth.exe`` and the corresponding
``build/lib/cloth/stdlib`` and ``build/lib/cloth/<target>/libcloth_runtime.a``.
The compiler reports the target with ``--print-target``. When the C toolchain
uses another spelling, Make keeps the archive under that name too. Keep
the compiler and its ``lib/`` directory together when moving a build.

Use ``BUILD_DIR`` to choose the output directory. Run ``make stdlib``
to refresh the bundled sources or ``make runtime`` to build the runtime
archive. The `Shuttle project guide <../shuttle/index.rst>`_ explains
how to build a project and select a second target width.

The ``run`` target checks `Library.co
<../../Compiler/Stdlib/StandardLibrary/src/Library.co>`_ and its imports
in library mode. Success is silent apart from Make's command output.
Next, `run your first program <../guide/FirstProgram.rst>`_,
`validate the standard library <StandardLibrary.rst#validate-the-library-sources>`_
or `run the test suite <Testing.rst>`_.

Rebuilding with your own compiler
---------------------------------

Run ``make selfhost`` to rebuild with the current ``build/cloth``. This lets you
use local compiler changes before the next seed release. If the driver is
missing, Make uses the installed seed. A failed rebuild leaves the previous
driver in place.

Run ``make bootstrap`` to start from the seed and verify that two consecutive
builds match byte for byte. If the first two differ, the second compiler
must reproduce itself in a third build. The build reports the elapsed time
for each stage. Both commands leave the installed seed intact.

`Contributing to Cloth <index.rst>`__
