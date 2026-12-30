.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Compiling C bindings
====================

To call a `C function <../../language/interop/Declarations.rst>`__, put its
declaration in a header visible to Clang and add a binding in the Cloth
file. From the checkout root, compile and run the ``add_one`` example. It
exits with status 42.

.. code-block:: sh

   inputs=Compiler/Tests/Frontend/Driver/Inputs/c-interop
   build/cloth --kind executable --src "$inputs/main.co" --c-source "$inputs/add.c" -o build/binding.o
   cc build/binding.o -o build/binding
   build/binding

Pass ``--c-include DIR`` to add a header directory. You can repeat either
C option. Source checks validate the C declarations and bodies too.
A mismatched C prototype fails during compilation.

Cloth looks for ``clang`` on the executable search path. Set ``CLOTH_CLANG``
to select a Clang executable from the same LLVM release as Cloth. The
compiler passes its target to Clang and includes the compiled C in object,
assembly and IR output.

A prebuilt library carries the C implementation in its object. A program
using the library needs its public Cloth API. See `C sources and headers in
Shuttle <../../shuttle/C.rst>`_ for manifest examples.

When a vendor supplies a static library, pass it after the objects that
call it, for example ``cc main.o libmeter.a -o answer``. A Shuttle module
can declare the archive once for every consumer, including prebuilt
consumers. See `Link a static C library <../../shuttle/Archives.rst>`_.

Shuttle can `generate a module from a C header
<../../shuttle/Bindings.rst>`__.
The same rules for `scalar types <../../language/interop/CallingC.rst>`__,
`byte buffers <../../language/interop/Buffers.rst>`__ and
`native code safety <../../language/interop/Safety.rst>`__ apply to
generated and handwritten bindings.

`Driver <index.rst>`__
