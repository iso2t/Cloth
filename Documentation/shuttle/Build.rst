.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Building a target
=================

Use ``shuttle build [TARGET] [OPTIONS]`` to build a single target
and its dependencies. On success, Shuttle prints the path to the
executable or library object. Run ``shuttle build --help`` for the
command summary.

Shuttle searches the current directory and its parents for the nearest
``build.k``. To select a project explicitly, pass ``--manifest-path PATH``
with the manifest file or its directory.

If you omit ``TARGET``, Shuttle looks for the target that inherits the
project name. If every target has an explicit name, Shuttle builds the sole
target or lists the choices when there are several.

Output paths
------------

By default, each artifact goes under ``build/<target-triple>/``. Set
``output "out"`` in ``build.k`` to change the project's output directory.

For one build, ``shuttle build --output-dir DIR`` overrides that setting and
prints the path to ``DIR/<target-triple>/<artifact>``. A relative ``DIR``
starts at the current working directory. Prebuilt dependencies keep their own
output locations. Use separate directories for concurrent builds if you want
to keep both results.

Publishing a successful build
-----------------------------

Shuttle replaces existing files only after compilation and linking succeed.
If the replacement fails, it restores the previous executables and library
objects and removes any new outputs. If the filesystem prevents a restore,
Shuttle reports the affected path and keeps the backups for recovery.

Concurrent builds use ``.shuttle.lock`` in the output directory to publish
one at a time. If a process stops partway through, the next build or project
that reads the prebuilt target restores the previous set before using it.

For a complete project, see `building the calculator <Targets.rst>`__.
For ``--compiler``, ``--target-bits`` and the link inputs, see
`tool selection <Toolchain.rst>`__.

`Shuttle manual <index.rst>`__
