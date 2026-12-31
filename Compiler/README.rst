.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

The Cloth compiler
==================

From the repository root, run ``make`` to build the Cloth compiler. The
`project manifest <build.k>`__ declares the driver and four modules. The
commands below assume that the directory containing ``build/cloth`` is on your
``PATH``.

* `Build prerequisites <../Documentation/contributing/Building.rst>`__
* `Cloth compiler manual <../Documentation/compiler/index.rst>`__
* `Frontend <../Documentation/internals/frontend/index.rst>`__ and `backend <../Documentation/internals/backend/index.rst>`__
* `Diagnostics <../Documentation/internals/diagnostics/index.rst>`__ and `native support <../Documentation/internals/runtime/index.rst>`__
* `Standard library <../Documentation/stdlib/index.rst>`__

Check a program
---------------

Run ``cloth --src main.co`` to check a library. Add ``--kind executable``
to check the entry point. See `compiler flags <../Documentation/compiler/Flags.rst>`__.

Inspect declarations
--------------------

Run ``cloth -S --src main.co`` to see `names, signatures and source positions
<../Documentation/compiler/driver/Inspection.rst#inspect-declarations>`__.

Read the tree
-------------

Use ``cloth -P --src main.co`` to `inspect the syntax tree
<../Documentation/compiler/driver/Inspection.rst#read-the-tree>`__ before name resolution.

Emit a program
--------------

Choose `object code, assembly or LLVM IR <../Documentation/compiler/driver/Output.rst>`__.
To run a program, `link the object with the runtime <../Documentation/compiler/driver/Linking.rst>`__.

Compile a library and its client
--------------------------------

Follow the `library example
<../Documentation/compiler/driver/Libraries.rst>`__ to compile a library and a
program that calls it, then link their objects together.

Compile native bindings
-----------------------

Use `the C binding example <../Documentation/compiler/driver/C.rst>`__ to compile
a companion source file and supply its header search path. For native
instructions, see `assembly functions and register bindings
<../Documentation/language/interop/index.rst>`__ and `checking and emitting
assembly <../Documentation/compiler/driver/Assembly.rst>`__.

Build the LLVM backend
----------------------

To compile the backend on its own, `select the LLVM headers and build the
backend target <../Documentation/contributing/Backend.rst>`__.

Install the first seed
----------------------

`Install a verified release <../Documentation/contributing/Bootstrap.rst>`__ to compile
Cloth for the first time.

Install a seed offline
----------------------

Use a `downloaded archive and its verified manifest
<../Documentation/contributing/Bootstrap.rst#install-a-seed-offline>`__.

Build from the release
----------------------

Run ``make`` to `build with the installed seed
<../Documentation/contributing/Bootstrap.rst#build-from-the-release>`__.

Rebuild the compiler with itself
--------------------------------

Use ``make selfhost`` for a local rebuild or ``make bootstrap`` to
`compare consecutive builds <../Documentation/contributing/Bootstrap.rst#rebuild-the-compiler-with-itself>`__.

Build a seed archive
--------------------

Run ``make package-seed`` to `package the compiler, runtime and library
<../Documentation/contributing/Releases.rst>`__.

Publish a seed release
----------------------

`Run the release workflow <../Documentation/contributing/Releases.rst#publish-a-seed-release>`__
with a new tag after verifying the archives.
