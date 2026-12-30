.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

How To Build
============

Run GNU Make from the repository root. The compiler uses
`pipeline expressions <../language/expressions/Pipelines.rst>`_, so this
checkout requires the ``cloth-0.1.6`` seed or newer. If you have an older
seed, run ``make seed`` to update it before rebuilding.

A clean build installs the latest verified release seed, builds Shuttle
and the C runtime, then uses the seed to compile the
`Cloth compiler <../../Compiler/README.rst>`_. Subsequent builds reuse
the installed seed and rebuild changed inputs.

For local compiler development, run ``make selfhost`` to force one rebuild
with the current ``build/cloth``. This lets you use compiler speedups before
the next seed release. If the driver is missing, Make uses the installed
seed. A failed rebuild leaves the previous driver in place.

Run ``make bootstrap`` to start from the seed and verify that two consecutive
builds match byte for byte. If the first two differ, the second compiler
must reproduce itself in a third build. The build reports the elapsed time
for each stage. Both commands leave the installed seed intact.

Toolchain
---------

Install Python 3.11 or newer, Rust with Cargo, GNU Make, a C11 compiler,
a C++ linker driver for LLVM, Clang and the LLVM development files.
For online installation of signed seeds, install `GitHub CLI
<https://cli.github.com/>`_ with ``gh attestation verify`` support.
Select matching versions of Clang, the LLVM libraries and ``llvm-config``.
Use ``CC``, ``CXX``, ``CLOTH_CLANG`` and ``LLVM_CONFIG`` to override the tools.
The LLVM major version must match the one in the seed archive for your
host. Each signed `release <https://github.com/iso2t/Cloth/releases>`_
includes a ``seeds.json`` file listing the inner ZIP names with their LLVM
versions.

* Linux x86-64 and ARM64 use LLVM 18. On Ubuntu 24.04, with Rust and
  Cargo installed, run the following commands.

  .. code-block:: sh

     sudo apt install make python3 gcc-14 g++-14 llvm-18-dev llvm-18-tools clang-18
     export PATH="$(llvm-config-18 --bindir):$PATH"
     export CC=gcc-14 CXX=g++-14
     make -j2
     make run

* On Apple Silicon, use LLVM 18, GNU Make and the macOS 15 deployment
  target used by the release seed. With the Homebrew tools installed,
  run the following commands.

  .. code-block:: sh

     export PATH="$(brew --prefix llvm@18)/bin:$PATH"
     export MACOSX_DEPLOYMENT_TARGET=15.0
     gmake -j2 cloth_toolchain_triple=arm64-apple-macosx15.0.0

* Windows x86-64 uses the MSYS2 UCRT64 GCC, Make, LLVM 22 and Clang
  tools. Put the UCRT64 binary directory on ``PATH`` so the compiler
  can load its DLLs. From PowerShell, run ``mingw32-make -j2`` followed
  by ``mingw32-make run``.

See the `CI setup <../../.github/actions/cloth-toolchain/action.yml>`_
for the exact tools used on each runner. For a local seed or a previously
downloaded archive, see `installing a seed offline
<../../Compiler/README.rst#install-a-seed-offline>`_.

Using the build
---------------

Make writes ``build/cloth`` or ``build/cloth.exe`` and the corresponding
``build/lib/cloth/stdlib`` and ``build/lib/cloth/<target>/libcloth_runtime.a``.
The compiler reports the target with ``--print-target``. When the C toolchain
uses another spelling, Make keeps the archive under that name too. Keep
the compiler and its ``lib/`` directory together when moving a build.

Use ``BUILD_DIR`` to choose the output directory. Run ``make stdlib``
to refresh the bundled sources or ``make runtime`` to build the runtime
archive. The `Shuttle project guide <../../Shuttle/README.rst>`_ explains
how to build a project and select a second target width.

The ``run`` target checks `Library.co
<../../Compiler/Stdlib/StandardLibrary/src/Library.co>`_ and its imports
in library mode. Success is silent apart from Make's command output.
Next, `run your first program <../getting-started/FirstProgram.rst>`_,
`validate the standard library <../../Compiler/Stdlib/README.rst#validate-the-library-sources>`_
or `run the test suite <../contributing/Testing.rst>`_.
