.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Set up the tools
================

Shuttle creates projects and runs your programs. It calls ``cloth`` to compile
your code and a C compiler driver (usually ``cc`` on Unix or ``gcc`` on
Windows) to link it. If both ``shuttle`` and ``cloth`` are already on your
search path, skip to the two commands at the bottom of this page.

To build the tools from a checkout, follow the `build instructions
<../contributing/Building.rst>`__. A default build puts ``cloth`` in
``build/`` and ``shuttle`` in ``build/shuttle/debug/``. Leave ``cloth`` beside
its ``lib/`` directory so it can find the standard library and the runtime.

From the checkout root, add both directories to your search path for this
terminal session. In a POSIX shell, run the following command.

.. code-block:: sh

   export PATH="$PWD/build:$PWD/build/shuttle/debug:$PATH"

In PowerShell, use this command instead.

.. code-block:: powershell

   $env:Path = "$PWD\build;$PWD\build\shuttle\debug;$env:Path"

Check that your terminal can find both tools.

.. code-block:: sh

   cloth --version
   shuttle --help

You should see the compiler version followed by Shuttle’s list of commands.
If either command is missing, check the two directories you added to
``PATH``. If Shuttle starts but can’t find ``cloth``, see `tool selection
<../shuttle/Toolchain.rst>`__.

`Next — Run your first Cloth program <FirstProgram.rst>`__

`The Cloth guide <index.rst>`__
