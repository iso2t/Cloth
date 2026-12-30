.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Generating bindings from a C header
===================================

Add ``bindings`` to a target's or included module's ``native "c"`` block.
For example, this ``build.k`` publishes a library named ``MeterRaw``
directly from ``vendor headers/meter.h``.

.. code-block:: text

   project "meter" {
       target "library" module="MeterRaw" {
           native "c" {
               include-dir "vendor headers"
               bindings "MeterRaw" header="meter.h" {
                   select "meter_status"
                   select "METER_COUNT" as="count"
               }
           }
       }
   }

Given the following header, a consumer that declares ``uses "MeterRaw"``
can call the generated functions with an ordinary Cloth import.

.. code-block:: c

   #include <stddef.h>
   typedef size_t meter_size;
   #define METER_COUNT ((meter_size)2)
   static inline int meter_status(meter_size n) { return (int)(40 + n); }

.. code-block:: text

   using MeterRaw: meter_status, count;
   pub fn<int> main() = meter_status(count()) -> int;

Shuttle turns the macro ``METER_COUNT`` into the function ``count()``. It
returns 2, so ``meter_status(count())`` returns 42. Running ``shuttle run`` in
the consumer gives exit status 42.

For a function defined outside the header, declare its companion source or
archive in the library project. To use a generated module privately, give it
a separate name and import it from the target's handwritten Cloth sources.

Selecting declarations
----------------------

Each ``select`` names a declaration in the header or its includes. Use ``as``
to choose a Cloth name, for example when a C name is a Cloth keyword. Without
any selections, Shuttle considers declarations written in the named header and
reads its includes to resolve types.

Functions need a fixed C prototype with supported scalar types or declared
byte buffers. Shuttle resolves typedefs in signatures, including aliases of
``size_t``. Scalar object-like macros and C enumerators become typed,
zero-argument functions. To preserve how a function-like macro evaluates its
arguments, wrap it in a handwritten C body.

Shuttle reports skipped declarations at their header locations. Explicitly
selecting an unsupported item fails the build.

Borrowing a byte buffer
-----------------------

To bind a C function that consumes bytes synchronously, name its pointer
and count in the selection. For example, for ``meter_checksum(const unsigned
char *data, size_t length, unsigned int seed)``, use the following selection
inside the header's ``bindings`` block.

.. code-block:: text

   select "meter_checksum" as="checksum" {
       borrow "data" count="length"
   }

Cloth callers write ``checksum(bytes, 2)``. Shuttle emits a single
``final unsigned int<8>[] data`` parameter for the adjacent C pointer and
count, followed by ``seed``. The pointer must point to read-only bytes, and
the count must match the target's ``size_t``. Repeat ``borrow`` for a second
pair in the same function. Each declaration promises that C accepts
``(NULL, 0)`` for empty input and finishes using the bytes within the call.
Check the vendor's contract before making that promise. See
`Passing a read-only byte buffer
<../language/interop/Buffers.rst>`_.

Building and distributing a generated module
--------------------------------------------

Generation uses the library project's ``CLOTH_CLANG``, target and ordered
include directories. Install the matching ``libclang`` shared library. If
several LLVM installations are present, set ``LIBCLANG_PATH`` to the directory
containing ``libclang.dll`` or ``libclang.so``.

Shuttle reads the headers again on every source build. It writes the generated
source beside the target as ``<target>.<module>.co``. For a prebuilt
``MeterRaw`` library, distribute ``meter.MeterRaw.co`` with ``meter.o`` in the
library's target-triple directory. A project using the library can then check
the published API and run without the private headers, Clang or libclang.

`Shuttle manual <index.rst>`__
