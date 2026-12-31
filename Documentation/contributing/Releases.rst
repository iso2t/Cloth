.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Packaging and publishing a seed
===============================

Run ``make package-seed`` from a Git checkout. The build compares
consecutive compiler builds and packages the verified compiler with this
revision's runtime, standard library, licenses and file hashes. Look in
``build/seeds/`` for the inner ZIP and its ``.sha256`` sidecar.

The manifest identifies the current Git commit. Use a clean revision for
distribution. Packaging checks both ``llvm-config`` and Clang against
the `pinned version <../../Compiler/Bootstrap/llvm-version.txt>`_ and
records both versions in ``seed.json``. The release job rejects a set
if any host used a different LLVM or Clang version.

Publish a seed release
----------------------

Open `Bootstrap seeds <https://github.com/iso2t/Cloth/actions/workflows/bootstrap-seeds.yml>`_,
choose **Run workflow** on ``master`` and enter a new release tag. Leave the
tag blank to build and verify the archives without publishing.

The `workflow <../../.github/workflows/bootstrap-seeds.yml>`_ bootstraps the compiler
for each host, installs each archive in a fresh checkout of the same commit
and runs ``python Compiler/Bootstrap/seed.py verify`` with the freshly built
Shuttle. The rebuild must match the packaged executable byte for byte.
After all four hosts pass, the publish job generates and signs ``seeds.json``
and publishes the archives, manifest and attestation as the latest release.

`Contributing to Cloth <index.rst>`__
