.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Running a project
=================

Run ``shuttle run`` inside a project to build it and start its executable.
From another directory, give Shuttle the project directory or its ``build.k``.
The full command is ``shuttle run [PATH] [--target NAME] [OPTIONS] [--
ARGS...]``.

Put arguments for the program after ``--``. From the Cloth checkout, this
command prints 42. The quotes keep the shell from expanding ``*`` to
filenames.

.. code-block:: sh

   shuttle run examples/calculator -- 6 '*' 7

What gets built
---------------

Shuttle looks for ``build.k`` in the given directory and its parents. With
no path, it starts in the current directory.

It builds every declared executable and library. It also compiles each
included module with an ``api``, even if no executable uses it. A module
that contains a target's entry file builds with that target. Each executable
links its own ``uses`` dependencies. All compilation and linking must
succeed before the program starts.

Choosing the executable and reading its status
----------------------------------------------

Shuttle runs the executable that inherits the project name, or the sole
executable if there is only one. To choose among several named executables,
use ``shuttle run --target NAME``.

The program starts in the project directory and inherits standard input,
output and error. When ``main`` returns or the program calls ``std::exit``,
Shuttle writes ``Process finished with exit code: <code>`` to standard error
and passes that status to its caller. POSIX systems expose the low eight bits,
so ``std::exit(263)`` gives Shuttle exit code 7.

Use the same `toolchain options <Toolchain.rst>`__ as for ``build``.
``--output-dir`` is specific to ``build``. Use ``--manifest-path PATH``
in place of the positional project path.

`Shuttle manual <index.rst>`__
