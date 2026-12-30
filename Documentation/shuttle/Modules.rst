.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Modules and imports
===================

A module gives related source files one import name. To try this
example, start with a `new executable <Init.rst>`__.

Run this command from the project directory or one of its subdirectories.

.. code-block:: sh

   shuttle init --module Arithmetic

Shuttle finds the nearest ``build.k`` and adds ``include "Arithmetic"``.
The new ``Arithmetic/`` directory at the project root contains ``module.k``
and ``src/api.co``. Module names must be available in the project and follow
Cloth's identifier rules. ``init --module``, ``build.k`` and ``module.k`` all
reject reserved keywords such as ``fn`` and the lone underscore ``_``.

Use the module
--------------

The generated ``Arithmetic/src/api.co`` exports ``answer()``. Replace the
executable target in ``build.k`` with this one. The ``uses`` line tells
Shuttle that the executable depends on ``Arithmetic``.

.. code-block:: text

   target "executable" entry="src/main.co" {
       uses "Arithmetic"
   }

Now replace ``src/main.co`` with the code below. The ``using`` declaration
brings ``answer`` into scope in this file. Run ``shuttle run`` from the
project directory. The program prints nothing and exits with status 42.

.. code-block:: text

   using Arithmetic : answer;
   pub fn<int> main() = answer();

Interrupted updates
-------------------

Shuttle uses ``.shuttle.lock`` in the project root to let only one process
update ``build.k`` at a time. If an interrupted command creates the directory
without adding the ``include`` line, rerun ``shuttle init --module NAME`` to
finish registering it.

`Shuttle manual <index.rst>`__
