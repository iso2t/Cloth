.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Seeds and self-hosting
======================

A seed is the compiler that builds the first copy of Cloth in a checkout. This
checkout needs the `cloth-0.1.6 seed
<https://github.com/iso2t/Cloth/releases/tag/cloth-0.1.6>`_ or newer. On a
fresh checkout, ``make`` installs the seed from the `latest full release
<https://github.com/iso2t/Cloth/releases>`_. For just the seed, run
``make seed``. Subsequent builds can reuse it offline.

The `seed tool <../../Compiler/Bootstrap/seed.py>`_ downloads the release's
``seeds.json`` and its attestation. It uses `GitHub CLI
<https://cli.github.com/manual/gh_attestation_verify>`_ to verify that the
Bootstrap seeds workflow on ``master`` signed the manifest at the stated
commit. It checks both ZIP files against the signed hashes, then verifies
the packaged files, revision, host and versions of Cloth, LLVM and Clang.

Before installing the seed, the tool compiles, links and runs a small program.
The installed executable is ``Compiler/build/self-host/Bootstrap``, with an
``.exe`` extension on Windows.

If GitHub has no full release, an asset is missing or verification fails,
installation stops. An update keeps the existing seed in place until the
checks pass and prints its backup path on success. Only seeds installed
from a release carry the ``release.sha256`` marker. Move an installation
without this marker aside before switching to a release.

Starting with cloth-0.1.6
~~~~~~~~~~~~~~~~~~~~~~~~~

The ``cloth-0.1.6`` release predates the shared
`23.1.8 toolchain <Building.rst#toolchain>`_. Its compiler loads the
LLVM library it was linked against and needs the corresponding Clang
to emit C bitcode. Keep 23.1.8 first on ``PATH``. Before installing
or using the old seed, set ``CLOTH_SEED_CLANG`` for your host.

* On Ubuntu, install ``clang-18`` and set
  ``CLOTH_SEED_CLANG=/usr/bin/clang-18`` (18.1.3).
* On Apple Silicon, install ``llvm@18`` with Homebrew and set
  ``CLOTH_SEED_CLANG="$(brew --prefix llvm@18)/bin/clang"`` (18.1.8).
* On Windows, keep the UCRT64 22.1.8 ``clang``, ``clang-libs`` and
  ``llvm-libs`` packages in a separate directory. Point ``CLOTH_SEED_CLANG``
  at its ``clang.exe`` and make ``libLLVM-22.dll`` available to the old seed.

Export the variable in the shell that runs Make. Only the old seed uses
this driver for its smoke test and the first build. That build uses
23.1.8 headers and links to LLVM 23.1.8. Later stages use Clang 23.1.8.
Once you install a 23.1.8 seed you can remove the older tools.

Install a seed offline
~~~~~~~~~~~~~~~~~~~~~~

For a published release, bring the host's outer ZIP and an independently
verified copy of ``seeds.json`` from the same release. Supply both paths
to install or update the seed without contacting GitHub.

.. code-block:: sh

   make seed SEED_ARCHIVE=/path/to/asset.zip SEED_MANIFEST=/path/to/seeds.json

The equivalent ``seed.py fetch`` options are ``--archive`` and ``--manifest``.
The installer checks both ZIP hashes and the release revision before
running the compiler.

For a separately built seed, use the inner ZIP and its trusted SHA-256
digest. The destination directory must not already exist. This command
installs a local seed without a release marker.

.. code-block:: sh

   python3 Compiler/Bootstrap/seed.py install /path/to/seed.zip --sha256 "$sha256"

Build from the release
----------------------

Run ``make`` to produce ``build/cloth``. The `Shuttle project <../../Compiler/build.k>`_
selects the installed seed. The build passes the current standard library
and C runtime to Shuttle. Each bootstrap stage runs
``shuttle build --output-dir`` with a fresh temporary directory so another
build in the same checkout cannot replace its result before verification.
The `linker driver <../../Compiler/Bootstrap/llvm-link>`_ links against the selected LLVM
installation and embeds the target triple.

Shuttle builds the compiler directly from the checkout. Both the installed
seed and a starter passed with ``--compiler`` must support the
`pipeline expressions <../language/expressions/Pipelines.rst>`_
used in the compiler.
The `bootstrap script <../../Compiler/Bootstrap/seed.py>`_ checks the starter's
``--version`` before invoking Shuttle. Some development builds reported
0.1.6 before they supported pipelines. If you have one of these builds,
run ``make seed`` followed by ``make bootstrap`` to rebuild from the release.

Compiler builds record runtime diagnostic paths relative to the checkout
or the bundled standard library. For example, a failed AST child lookup
points to `Compiler/Frontend/src/ast/source_unit.co <../../Compiler/Frontend/src/ast/source_unit.co>`_.
This keeps the seed reproducible when another checkout builds it again.

Rebuild the compiler with itself
--------------------------------

Run ``make bootstrap`` to build stage 1 with the installed seed and stage 2
with stage 1. If code generation changed, the executables may differ. In
that case stage 2 builds stage 3, which must match stage 2 byte for byte.

Only two consecutive matching builds can replace the normal compiler. The
installed seed stays unchanged. Run ``make test-bootstrap`` to include the
`regression suite <Testing.rst>`_ after the comparison.

`Contributing to Cloth <index.rst>`__
