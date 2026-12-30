.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Working on the standard library
===============================

The compiler finds the bundled sources in ``lib/cloth/stdlib`` relative to
its executable. To use the sources in this checkout, pass
``--stdlib Compiler/Stdlib/StandardLibrary/src``. The frontend checks reachable
modules together.

Validate the library sources
----------------------------

Run these commands from ``Compiler/Stdlib/`` in the checkout. Use ``mingw32-make``
in place of ``make`` on Windows with MinGW.

.. code-block:: sh

   make -C ../.. run
   make -C ../.. test-file CASE=Compiler/Tests/Frontend/Semantic/stdlib-modules.test
   make -C ../.. test-file CASE=Compiler/Tests/Frontend/Driver/stdlib-native.test

The first command checks the `library entry
<../../Compiler/Stdlib/StandardLibrary/src/Library.co>`_ and its imports. The
second checks all shipped modules at each supported target width, using a
separate program to import modules outside that entry. The third links and
runs programs that use collections, math, text, paths and files. See the
`full-library fixture
<../../Compiler/Tests/Frontend/Semantic/stdlib-modules.test>`_ and the `test
prerequisites <Testing.rst#test-dependencies>`_.

To run the collection example from the repository root, compile the consumer
and link its object with the runtime archive for the target.

.. code-block:: sh

   build/cloth --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/stdlib-collections.co --emit-object build/collections.o
   cc build/collections.o "build/lib/cloth/$(build/cloth --print-target)/libcloth_runtime.a" -o build/collections

Running ``build/collections`` prints ``40`` and ``2`` on separate lines as the
owned children are destroyed, then exits with status 42. On Windows use
``build/cloth.exe``, MinGW ``gcc``, and ``build/collections.exe``, adding
``-lshell32`` to the link command. For the text and file link inputs,
see the `runtime dependencies <../compiler/driver/Linking.rst#runtime-dependencies>`_.

Check a single module
~~~~~~~~~~~~~~~~~~~~~

To check edits to ``std::strings``, save this import in ``build/check.co``
at the repository root.

.. code-block:: text

   using std::strings;

From the repository root, run the checks against the working copy of the
standard library. On Windows use ``build/cloth.exe``.

.. code-block:: sh

   build/cloth --kind library --stdlib Compiler/Stdlib/StandardLibrary/src --target-bits 32 --src build/check.co
   build/cloth --kind library --stdlib Compiler/Stdlib/StandardLibrary/src --target-bits 64 --src build/check.co

A successful check prints nothing and exits with status 0. Why import the
module? The decoder's ``text.utf8.decode`` intrinsic requires an import from
the selected standard library. Passing ``std/strings.co`` directly to
``--src`` gives ``C3136``.

To check another module, change the import in ``check.co`` to
``using std::files;``, ``using std::collections;`` or ``using std::math;``.

Pointers and references in library code
---------------------------------------

Spell out the type of a borrowed local or parameter. For example,
``char& scalar = scalars[i];`` names an array element so assigning to
``scalar`` updates that element. Use ``int<64>* p := &seed;`` to keep
the address of a seed and ``*p`` to access it. For a read-only borrow,
use ``final T&`` on a reference parameter or ``const T*`` on a pointer.
Use value parameters for inputs that callers can supply as literals or
computed expressions. See the `reference parameter rules
<../language/types/References.rst#reference-parameters>`_.

`Contributing to Cloth <index.rst>`__
