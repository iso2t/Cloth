.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Native libraries
================

To compile a library separately, give it a module name. Use that name with
``--module-name`` when building the library and with ``--extern`` when
compiling a program that calls it. The example uses the `Arithmetic library
and client <../../../Compiler/Tests/Frontend/Driver/Inputs/native-library>`__
from the checkout.

.. code-block:: sh

   ./build/cloth --kind library --module-name Arithmetic --src Compiler/Tests/Frontend/Driver/Inputs/native-library/api.co -o build/arithmetic.o
   ./build/cloth --kind executable --extern Arithmetic=Compiler/Tests/Frontend/Driver/Inputs/native-library/api.co --src Compiler/Tests/Frontend/Driver/Inputs/native-library/main.co -o build/answer.o
   cc build/answer.o build/arithmetic.o -o build/answer

The executable calls both ``pick(int)`` and ``pick(bool)`` and returns 42.
Notice that ``--extern`` points to ``api.co``. The compiler needs the source
to check calls, fill in default arguments and specialize generic functions.
The linker needs ``arithmetic.o`` for the library's public, concrete top-level
functions.

Imports from a library resolve relative to its entry directory and the
configured standard library root.

Exported signatures
-------------------

Library functions can take and return integers, floats, booleans, characters,
strings and their nullable forms. A parameter of type
``final unsigned int<8>[]`` accepts a read-only byte buffer.

A library can also take references or pointer chains to integer, float,
boolean or character storage, including nullable values. It can return a
pointer or a writable reference to caller storage. See `Returning a borrowed
pointer <../../language/types/Pointers.rst#returning-a-borrowed-pointer>`_ and
`Returning a borrowed reference
<../../language/types/References.rst#returning-a-borrowed-reference>`_.

A result can be a struct whose fields are integers, floats, booleans or
characters. Both the struct and its fields can be nullable. Multiple results
can include a struct, and a function can also return ``void``. The `Geometry
consumer
<../../../Compiler/Tests/Frontend/Driver/Inputs/native-library/geometry-main.co>`_
reads ``origin().x`` from a separately compiled library.

An unsupported concrete export produces ``C4030`` at its declaration.
For example, a library can use a `variant
<../../language/declarations/Variants.rst>`__ internally, but a native
export cannot accept or return it, even inside a struct. Ordinary
source imports still support
the full set of types the backend can lower within one object.

For calls that use the runtime, pass the target's
``libcloth_runtime.a`` after the objects on the linker command line.
The `Shuttle build command <../../shuttle/index.rst>`_ selects the
archive and system libraries automatically.

Interface records
-----------------

A named library object records the target triple, module name and checked
native interfaces for the library and its imports. For each export it
records the parameter names in order, which parameters have defaults and the
parameter and result types.

Reordering overload declarations preserves the interface. Changing which
parameter supplies a returned pointer or reference requires a rebuild.
Shuttle checks these records when linking a prebuilt library, including
calls that the library makes to other libraries.

The record also includes public constants and their values. Changing
an exported constant can change a caller even when every function
signature stays the same. Use ``--record-extern-interfaces`` to include
all external interfaces.

Ownership across source imports
-------------------------------

A source import checks the provider's body and each concrete specialization
again. A new requirement to pass an owner or a change from a fresh result
to an alias can invalidate callers even when the written signature stays
the same. Recheck source consumers after such changes.

Native exports cannot pass class handles or aggregates containing class
handles. They still report ``C4030``. The current native interface record
therefore carries no class ownership guarantees. A missing body supplies
no such guarantee. The borrow records below remain part of the interface.

Borrowed arguments and results
------------------------------

For each borrow, the record includes the borrow layout version, reference
write access, the order and qualifiers of nullable and pointer layers, and the
parameter that supplies a borrowed result or pointer default. In the `pointer
library
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/pointer_results_api.co>`_,
``throughDefault(p, q, r)`` returns ``r``. Omitting ``r`` selects ``q``, and
omitting both selects ``p``.

The caller and library use the same borrow descriptor. This preserves
object, array and constraint checks even when only the caller knows where
the storage came from.

Build the library and client separately with the commands below. Running
``build/pointer-client`` with no arguments gives exit status 42. Run
``build/pointer-client array`` to see the runtime error for an invalidated
array element.

.. code-block:: sh

   compiler="$PWD/build/cloth"
   inputs=Compiler/Tests/Frontend/Driver/Inputs/storage_refs
   target=$("$compiler" --print-target)
   "$compiler" --target "$target" --kind library --module-name pointer_results_api \
       --src "$inputs/pointer_results_api.co" --emit-object build/pointer-api.o
   "$compiler" --kind executable --extern "pointer_results_api=$inputs/pointer_results_api.co" \
       --src "$inputs/pointer_results.co" --emit-object build/pointer-client.o
   cc build/pointer-client.o build/pointer-api.o \
       "build/lib/cloth/$target/libcloth_runtime.a" -lm -o build/pointer-client
   build/pointer-client

When to rebuild
---------------

Borrow layout version 3 carries checks for `struct and class guards
<../../language/guards/Invariants.rst>`_. Rebuild
native libraries that pass or return pointers or references, including
providers that declare no guards themselves. A caller can pass a field
whose owner has an invariant. See the `separate library test
<../../../Compiler/Tests/Frontend/Driver/type-guard-library.test>`_.

Rebuild prebuilt Cloth libraries and the target runtime when upgrading
from the two-word string layout. The current string descriptor adds an
owner pointer, including for strings stored in arrays and structs. Shuttle
checks the interface record version even for libraries that only use
strings internally. Runtime functions that exchange string descriptors
use versioned link names so linking against an older archive reports a
missing symbol.

Exported functions use the ordinary value or reference calling convention.
Rebuild clients that called the former ``cloth_heap_v1`` entry points.
Pass a reference to update a caller's scalar in place. See
`Reference parameters <../../language/types/References.rst#reference-parameters>`_.

Rebuild prebuilt libraries that export or import a Cloth reference or
pointer from a compiler predating writable constrained borrows. The
current record carries the caller's numeric range across the library
boundary so the callee can check each store.

`Driver <index.rst>`__
