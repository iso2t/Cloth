.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Linking an executable
=====================

Compile the entry file once. Ordinary ``using`` imports bring the code
they need into the same object. Use a `separate library <Libraries.rst>`__
when you want to compile a dependency independently.

Functions in another file
-------------------------

Save these two files in the same directory. In ``build/helpers.co``,
declare the function ``pub`` so another Cloth file can import it.

.. code-block:: text

   pub fn<int> identity(int value) = value;

In ``build/main.co``, import the function by name.

.. code-block:: text

   using helpers: identity;

   pub fn<int> main () = identity(42);

From the repository root, compile the entry file and link the resulting
object.

.. code-block:: sh

   ./build/cloth --kind executable --src build/main.co --emit object
   cc build/main.o -o build/main

With MinGW, use ``gcc build/main.o -o build/main.exe`` for the link
command. The program exits with status 42. Both functions are in
``main.o``. Only ``main`` has external linkage. The imported ``identity``
is local to the object.

Runtime dependencies
--------------------

Programs that allocate storage, use text, check bounds or accept command-line
arguments need the target's runtime. Link the archive **after** the
objects that refer to it. On Unix include ``-lm`` after the archive.

.. code-block:: sh

   target=$(build/cloth --print-target)
   build/cloth --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/println.co -o build/println.o
   cc build/println.o "build/lib/cloth/$target/libcloth_runtime.a" -lm -o build/println
   build/println

Use the same target and pointer width for the compiler, linker and
runtime. On MinGW use ``gcc`` and add ``-lshell32`` for the wide command
line. `Shuttle <../../shuttle/index.rst>`__ selects the runtime and
system libraries for you. For the individual C sources, see
`runtime components <../../internals/runtime/Components.rst>`__.

Runtime compatibility
---------------------

Cloth 0.1.4 is the oldest supported compiler for object files linked
with this runtime. Before relinking, rebuild older Cloth objects,
including those in prebuilt libraries and static archives. This also
applies to development builds that reported 0.1.4 before the release.
Existing executables keep their statically linked runtime.

The native interface record identifies the target, module and exports.
It carries no compiler version, so some older objects may still link.
An undefined symbol such as ``cloth_rt_rows_assign`` can indicate a stale
object. Rebuild the library that references it as well as the executable.

For the C interface, see `calling the runtime <../../internals/runtime/Interface.rst>`__.

`Driver <index.rst>`__
