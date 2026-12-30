.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Runtime components
==================

For an application, `link the packaged archive
<../../compiler/driver/Linking.rst#runtime-dependencies>`__ for your target.
To build or debug individual components, start with the operation below. The
include flags assume you're in ``Compiler/``.

Text and arithmetic
-------------------

Console functions, formatting, string comparisons and methods, Unicode
character methods and UTF-8 decoding use `Compiler/Runtime/src/text.c
<../../../Compiler/Runtime/src/text.c>`_, the `float formatter
<../../../Compiler/Runtime/src/float_format.c>`_, the array and error
runtimes, custom-width arithmetic and the bundled `utf8proc source
<../../../Compiler/ThirdParty/utf8proc/utf8proc.c>`_. Compile with
``-IRuntime/include``, ``-IThirdParty/utf8proc`` and ``-DUTF8PROC_STATIC``.

Custom-width float arithmetic, comparisons, conversions and formatting use
`float.c <../../../Compiler/Runtime/src/float.c>`_, `integer.c
<../../../Compiler/Runtime/src/integer.c>`_ and the error runtime.
Exponentiation also uses `float_power.c
<../../../Compiler/Runtime/src/float_power.c>`_. On Unix, floating-point
remainder and exponentiation can require the platform math library. Put
``-lm`` after the objects when linking.

If a `range counter <../../language/control-flow/For.rst#integer-ranges>`_ is
wider than the target pointer, ``*=``, ``/=`` and ``%=`` steps also need
`Compiler/Runtime/src/integer.c <../../../Compiler/Runtime/src/integer.c>`_.
Counting leading or trailing zero bits on an integer wider than 64 bits uses
the same source.

Objects, arrays and files
-------------------------

Boxed numeric type tests and equality, class allocation, access, destruction,
method and state dispatch and checks on a struct receiver's owning object use
`Compiler/Runtime/src/object.c <../../../Compiler/Runtime/src/object.c>`_.
Compile with ``-IRuntime/include``. Classes with growable fields or growable
state payloads also use the array runtime.

Growable arrays use `Compiler/Runtime/src/array.c
<../../../Compiler/Runtime/src/array.c>`_ for allocation, copying and release,
and `Compiler/Runtime/src/errors.c <../../../Compiler/Runtime/src/errors.c>`_
for capacity, allocation, bounds and length errors. Rectangular growable
arrays also use `Compiler/Runtime/src/array_rows.c
<../../../Compiler/Runtime/src/array_rows.c>`_ to manage row buffers.

File and directory access uses `Compiler/Runtime/src/files.c
<../../../Compiler/Runtime/src/files.c>`_ with the object, array, text and
error runtimes. Destroying a file or directory search closes any handle it
still owns. The runtime also closes handles when the process releases its live
objects.

Failures and exit status
------------------------

Both forms of ``std::exit`` use `Compiler/Runtime/src/process.c
<../../../Compiler/Runtime/src/process.c>`_. The packaged runtime also
includes the `exit diagnostic
<../../../Compiler/Runtime/src/process_diagnostic.c>`_, the `Diagnostics
renderer <../../../Compiler/Diagnostics/src/cde/render.c>`_ and `Musubi
<../../../Compiler/ThirdParty/musubi/src/musubi_impl.c>`_. When compiling
those sources directly, add ``-IRuntime/include``, ``-IDiagnostics/include``,
``-IThirdParty/musubi`` and ``-DMU_API=``. An optional message goes to
standard output before the process exits. See `Ending the process
<../../stdlib/system/index.rst>`_ for byte and newline behavior.

The error reporter in `Compiler/Runtime/src/errors.c
<../../../Compiler/Runtime/src/errors.c>`_ handles numeric constraints,
integer division and remainder, negative integer exponents, invalid shifts,
float-to-integer conversions and invalid floating-point range endpoints or
steps. It also handles stalled range loops, array bounds, metadata errors and
ambiguous reference equality.

`Function and method guards <../../language/guards/Preconditions.rst>`_ and
`type guards <../../language/guards/Invariants.rst>`_ use `preconditions.c
<../../../Compiler/Runtime/src/preconditions.c>`_ and the same `diagnostic
renderer <../../../Compiler/Runtime/src/process_diagnostic.c>`_ as
``std::exit``. Type guards also use `object.c
<../../../Compiler/Runtime/src/object.c>`_ to check owners. Guard locations
carry source excerpts. When upgrading from text-only runtime reports, rebuild
the runtime and any objects that pass those locations.

`Runtime <index.rst>`__
