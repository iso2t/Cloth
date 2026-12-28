.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

.. _emitting-object-files-and-assembly:

Emitting object files, assembly, and LLVM IR
============================================

Compile the source file that defines ``main``. The emitted module
contains the entry point and the functions it calls. Link an
object with a C compiler for the same platform and width to produce an
executable. Shuttle handles these steps in `Run your first Cloth program
<../../getting-started/FirstProgram.rst>`_.

Entry point and output
----------------------

A native ``main`` can take no parameters or receive the command-line
arguments as ``string[]`` or ``string[]?``. The first element is the
first argument after the executable name. With no arguments, a
``string[]`` parameter receives an empty array and a ``string[]?``
parameter receives ``null``. Passing one empty string produces a
present array of length one. For example, this program returns the
number of arguments.

.. code-block:: text

   pub fn<isize> main(string[] args) = args::size -> isize;

Arguments are UTF-8 strings. On Windows the runtime converts the wide
command line into owned strings. On Linux it validates and borrows the
process argument bytes. A retained string stays readable after the
runtime releases the argument array. Invalid input produces a runtime
error before Cloth enters ``main``. Link programs that take arguments
with the runtime library described in `Runtime dependencies`_. On MinGW
add ``-lshell32``. See the `linked argument examples
<../../../Compiler/Tests/Frontend/Driver/entry-arguments.test>`_.

A ``void`` entry returns status zero. An ``isize`` or signed ``int``
result becomes a signed 32-bit native status. Narrow values are sign
extended and wider values contribute their low 32 bits. Windows reports
all 32 bits. A Linux parent observes the low eight bits.

Use ``--emit object`` to write an object beside the source. To inspect
assembly, use ``--emit assembly``. These commands write a listing to an
explicit path and assemble it for the native target with LLVM's assembler.

.. code-block:: sh

   ./build/cloth --kind executable --src build/main.co --emit assembly -o build/listing.s
   llvm-mc --filetype=obj build/listing.s -o build/listing.o

Use ``--emit llvm-ir`` to inspect the verified LLVM instructions before
machine code generation. The module's ``target triple`` matches
``--print-target`` for the selected width. These commands write the IR
for the console example and assemble it to LLVM bitcode.

.. code-block:: sh

   ./build/cloth --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/println.co --emit llvm-ir -o build/println.ll
   llvm-as build/println.ll -o build/println.bc

The destination directory must already exist. A successful write
replaces an existing regular file. If compilation fails, the old file
keeps its contents. Cloth rejects paths that would overwrite the entry
source or any of its imports.

On x86, ``--target-bits 32`` selects i386 and ``--target-bits 64``
selects x86-64. The toolchain used to build Cloth determines the object
format. Linux uses ELF and Windows uses COFF. The default width is the
native pointer width. The choice also affects `integer size and alignment
<../storage/Integers.rst>`_.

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

When updating C callers, use the current `runtime headers
<../../../Compiler/Runtime/include/>`_.

* Pass a ``ClothRowLayout`` to rectangular array operations.
* For owned class storage, initialize a ``uint64_t owner`` to zero. Bind
  the result of ``cloth_rt_object_create`` with
  ``cloth_rt_object_bind(&owner, handle, 1)``. Keep the slot at the same
  address until ``cloth_rt_object_cleanup(&owner, 0)`` destroys the instance
  and clears the slot. See the `native cleanup test
  <../../../Compiler/Tests/Frontend/Driver/Inputs/runtime-sizes.c>`_.
* Query a specific active state with ``cloth_rt_object_has_state`` and
  its tag. An object can have several active states at once.
* Use ``cloth_rt_number_box_owned`` and ``cloth_rt_number_constrain_owned``
  for numeric boxes. Each nonzero result owns one reference, even when
  two calls return the same handle. Use ``cloth_rt_number_retain`` for an
  extra copy and ``cloth_rt_number_drop`` for each reference you release.
* Use ``cloth_rt_text_substring`` with character indices to extract a string
  slice. The `standard library
  <../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_ handles
  trimming, prefix and suffix removal, case conversion and replacement.
  The `native text test
  <../../../Compiler/Tests/Frontend/Driver/Inputs/text-construction.c>`_
  shows how to measure the UTF-8 result and fill one reservation with
  mapped scalars and slices.
* Pass the source location to ``cloth_rt_report_exit_at`` for exit diagnostics.

Calling C functions
-------------------

Shuttle can generate an importable Cloth module for scalar functions,
read-only byte buffers and constants from a C header. It uses the same C bindings and target ABI as
the handwritten declarations below. See `Import a C header as a Cloth module
<../../../Shuttle/README.rst#import-a-c-header-as-a-cloth-module>`_.

Put a C preamble after the file's ``using`` imports and before its first
declaration. Braces enclose ordinary C. Bind a function from the header
with its C name, then call it by its Cloth name.

.. code-block:: text

   interop<C> {
       #include "add.h"
   }
   fn<int<32>> addOne(int<32> n) = interop<C>("add_one");
   pub fn<int> main() = addOne(41);

For a header declaring ``int add_one(int n);`` and an ``add.c`` defining
it as ``return n + 1;``, the resulting program exits with 42. Build and
link the example from the directory containing those three files.

.. code-block:: sh

   cloth --kind executable --src main.co --c-source add.c -o main.o
   cc main.o -o answer

A binding is a top-level function with required parameters. Parameters
and results accept ``int<N>`` and ``unsigned int<N>`` for widths of 8,
16, 32 or 64 bits. These match the target's ``intN_t`` and ``uintN_t``
types from ``<stdint.h>``. For example, a header declaration of
``uint16_t read_sample(int8_t channel);`` binds as follows.

.. code-block:: text

   fn<unsigned int<16>> sample(int<8> channel) = interop<C>("read_sample");

Clang checks the underlying C type of each typedef. On x86-64, the GNU
toolchains use ``long`` for ``int64_t`` on Linux and ``long long`` on Windows.
Plain C ``char`` is a distinct type from both ``signed char`` and
``unsigned char``.

Cloth ``usize`` matches C ``size_t`` for parameters and results. Its width
follows the target selected by ``--target-bits``. For example, a header
declaring ``size_t meter_advance_count(size_t start, unsigned int step);``
can supply a named binding. If the header also declares
``const char *meter_label(void);``, a braced body can measure that C string
and return its ending byte offset to Cloth.

.. code-block:: text

   interop<C> {
       #include "meter.h"
       #include <string.h>
   }
   fn<usize> advance(usize start, unsigned int<32> step) = interop<C>("meter_advance_count");
   fn<usize> labelEnd(usize start) = interop<C> { return start + strlen(meter_label()); };

C typedefs of ``size_t`` work in the same binding. When a header spells out
the integer type, it must match the target's typedef. For example, on x86-64
the GNU toolchains use ``unsigned long`` on Linux and ``unsigned long long``
on Windows.

Cloth ``float`` and ``float<32>`` match C ``float``. Cloth ``float<64>``
matches C ``double``. Clang checks that the target provides binary32 or
binary64 for each width the binding uses. For example, ``<math.h>`` exposes
a function at each precision for stepping to the next representable value.

.. code-block:: text

   interop<C> {
       #include <math.h>
   }
   fn<float> nextSample(float value, float toward) = interop<C>("nextafterf");
   fn<float<64>> nextReading(float<64> value, float<64> toward) = interop<C>("nextafter");

Starting at 1.0 and stepping toward 2.0 moves farther in single precision.
Link the math library after the object with ``cc main.o -lm -o answer``.
For a comparison that needs double precision, give the expected Cloth value
a type, for example ``float<64> expected = 16777217.0;``.

Cloth ``bool`` matches C ``_Bool``, including ``bool`` from ``<stdbool.h>``.
Use ``fn<void>`` for a function returning C ``void``. A zero-argument C
function needs a prototype such as ``int status(void);``. The C name can
also name a ``static inline`` function defined in the header.

To wrap a macro, give the Cloth function a C body. Suppose ``meter.h``
defines ``METER_READY`` as ``0x100``. The function below converts the set
bit to ``true``, and the program exits with 42.

.. code-block:: text

   interop<C> {
       #include "meter.h"
   }
   fn<bool> ready(int<32> flags) = interop<C> {
       return flags & METER_READY;
   };
   pub fn<int> main() = if (ready(256)) 42 else 1;

Named bindings must match the header's prototype. To expose a C predicate
declared as ``int meter_ready(void);`` as a Cloth ``bool``, use a C body
such as ``fn<bool> ready() = interop<C> { return meter_ready() != 0; };``.

The body uses C statements and ``return``. The closing ``};`` ends the
equals-bodied Cloth declaration. Use the Cloth parameter names directly
in C. Each must be a C identifier that keeps its spelling after preprocessing.
A ``final`` parameter is ``const`` inside C. Bodies in a Cloth file share
its preamble and are processed in declaration order. Clang checks every
binding and body, including unused functions. Errors inside a body point
to the original Cloth file.

Cloth matches braces before C preprocessing. Keep the block balanced as
written. A header can hold C code whose braces depend on macro expansion.
Quoted includes search beside the Cloth source, then the directories
passed with ``--c-include``. Provide one
``--c-source`` per companion translation unit. Use the same header in the
C implementation so its compiler also checks the definition.

Clang defaults to ``clang`` on the executable search path. Set
``CLOTH_CLANG`` to the Clang executable from the same LLVM release as Cloth
when using another installation. Cloth passes its selected target to Clang
and includes the compiled C in object, assembly and IR output. A prebuilt
library carries the C implementation in its object. Its consumers use the
public Cloth API. For manifest examples, see
`C sources and headers in Shuttle <../../../Shuttle/README.rst#c-sources-and-headers>`_.

When a vendor supplies a static library, pass it after the objects that
call it, for example ``cc main.o libmeter.a -o answer``. A Shuttle module
can declare the archive once for every consumer, including prebuilt
consumers. See `Link a static C library <../../../Shuttle/README.rst#link-a-static-c-library>`_.

Passing a read-only byte buffer
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Declare a C binding parameter as ``final unsigned int<8>[]`` to pass the
bytes of an array and their length together. For example, given this
C prototype, Cloth supplies the first two C arguments from ``data``.

.. code-block:: c

   unsigned int meter_checksum(const unsigned char *data, size_t length, unsigned int seed);

.. code-block:: text

   interop<C> {
       #include "bytes.h"
   }
   fn<unsigned int<32>> checksum(final unsigned int<8>[] data, unsigned int<32> seed) = interop<C>("meter_checksum");

   pub fn<int> main() {
       unsigned int<8>[] data = [0, 255, 7];
       return if (checksum(data, 2) == 826) 42 else 1;
   }

The C pointer designates ``length`` readable bytes, including any embedded
zeros. An empty array supplies ``(NULL, 0)``, including an array with reserved
capacity. The binding author promises that C accepts this empty case, reads
within the supplied length, and uses the address only until the call returns.
Clang checks the pointer and count types and diagnoses a declared non-null
requirement on a named binding. The C implementation is responsible for
honoring the lifetime and read-only contract.

Cloth evaluates arguments once in written order. It takes an independent
array snapshot at the point the argument is evaluated. A later argument
can overwrite cells, reserve space, clear the array or replace it. C sees
the earlier contents and their matching length. Passing the same array
twice takes a snapshot at each argument position. A fixed byte array can
also be passed to this parameter through the usual array conversion.
See the `executable checksum and argument-order example
<../../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes.co>`_ and its
`C reference caller <../../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes-reference.c>`_.

In a braced C body the parameter has two read-only fields, ``data`` and
``size``. For a synchronous API that requires a valid address even for
zero bytes, adapt the empty case inside that body.

.. code-block:: text

   fn<unsigned int<32>> checksumNonNull(final unsigned int<8>[] bytes) = interop<C> {
       static const unsigned char empty = 0;
       return vendor_checksum(bytes.size ? bytes.data : &empty, bytes.size);
   };

Native interop safety boundary
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``interop<C>`` is a trusted boundary, including bindings generated by
Shuttle. Shuttle requires an explicit `borrow declaration
<../../../Shuttle/README.rst#import-a-c-header-as-a-cloth-module>`_ for each
pointer and count pair it imports. Cloth checks ordinary Cloth ownership
and visitors up to the call.
The binding accepts only supported scalar values or a
``final unsigned int<8>[]`` input and returns only a scalar or ``void``.
It cannot pass a Cloth class, struct, string, pointer or reference through
that signature, or return a buffer or pointer manufactured by C.

For each byte-buffer argument, Cloth makes an independent snapshot when it
evaluates that argument. The C binding receives a ``const unsigned char *``
and a target-sized ``size_t``. The pointer designates exactly ``size``
readable bytes; it is ``NULL`` when ``size`` is zero. The snapshot stays
alive through the call. The binding must:

* Read only at offsets less than ``size``. A zero-length buffer has no
  readable byte, even if the C code substitutes a non-null sentinel.
* Treat the bytes as read-only. ``const`` catches direct writes in a C body;
  casting it away, writing through another alias, or freeing the pointer
  violates the binding contract.
* Use the pointer only during that call. Copy bytes into C-owned storage
  before returning if a library needs them later. Do not retain the
  pointer for a callback, worker thread or later call.
* Return through the normal call path so Cloth can run its cleanup. Do not
  jump over Cloth frames with ``longjmp`` or an equivalent native escape.

For a named binding, Cloth asks Clang to check the declared C function
prototype against the scalar types and, for each buffer, a const byte
pointer followed by ``size_t``. It rejects a declared non-null requirement
because Cloth can pass ``(NULL, 0)``. A braced C body receives a const
``bytes.data`` and ``bytes.size`` view; the body can adapt the empty case
for a vendor API. Clang checks C syntax and types, but neither it nor Cloth
can prove that an arbitrary C implementation respects bounds, mutability,
pointer lifetimes or the declared ABI. The author of linked C code and
braced bodies must uphold those conditions. A foreign caller that constructs
Cloth values directly must also supply valid values according to Cloth's
native ABI; Cloth does not validate arbitrary fabricated descriptors.
Native workers must follow the `Cloth thread boundary
<../../language/objects/Ownership.rst#thread-boundaries>`_ as well.

Native libraries
----------------

Give a library entry file a module name to emit its public, concrete
top-level functions. The same name binds the library when compiling a
consumer. The examples below use the sources from the
`native library fixture <../../../Compiler/Tests/Frontend/Driver/Inputs/native-library>`_.

.. code-block:: sh

   ./build/cloth --kind library --module-name Arithmetic --src Compiler/Tests/Frontend/Driver/Inputs/native-library/api.co -o build/arithmetic.o
   ./build/cloth --kind executable --extern Arithmetic=Compiler/Tests/Frontend/Driver/Inputs/native-library/api.co --src Compiler/Tests/Frontend/Driver/Inputs/native-library/main.co -o build/answer.o
   cc build/answer.o build/arithmetic.o -o build/answer

The consumer selects both ``pick(int)`` and ``pick(bool)`` and returns 42.
Imports from a library resolve relative to its entry directory and the
configured Stdlib root. Callers can use defaults from the library.
The source-backed interface also supplies generic bodies for local
specialization.

Named library objects record their target triple, module name, and checked
native interfaces for the library and its imported native modules. Each
export records its parameter names in order, which parameters have defaults,
and its parameter and result types. For borrows it also records the borrow
layout version, reference write access, qualifiers on every pointer layer,
and the source parameter of a borrowed result or pointer default. Reordering
overload declarations preserves the interface. Changing which parameter
supplies a returned pointer or reference requires rebuilding the provider. Shuttle
checks these records when linking a prebuilt, including calls made
inside that object to another library.

Borrow layout version 3 carries checks for `struct and class guards
<../../language/types/Declarations.rst#struct-and-class-guards>`_. Rebuild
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
`Reference parameters <../../language/expressions/Calls.rst#reference-parameters>`_.

Rebuild prebuilt libraries that export or import a Cloth reference or
pointer from a compiler predating writable constrained borrows. The
current record carries the caller's numeric range across the library
boundary so the callee can check each store.

Native library parameters accept integers, floats, booleans, characters,
strings, and their nullable forms. A library can also export a function
taking ``final unsigned int<8>[]`` as a read-only byte input.
A Cloth library can take references or pointer chains to integer, float,
boolean, or character slots, including nullable slots. It can return a
pointer or a writable reference to caller storage. See `Returning a borrowed
pointer <../../language/expressions/Calls.rst#returning-a-borrowed-pointer>`_
and `Returning a borrowed reference
<../../language/expressions/Calls.rst#returning-a-borrowed-reference>`_.
A function can return a scalar or string described above, its nullable form,
or a struct whose fields are integers, floats, booleans, or characters.
Both the struct and its scalar fields can be nullable. Multiple results
can include a struct, and a function can also return ``void``.
The `Geometry consumer <../../../Compiler/Tests/Frontend/Driver/Inputs/native-library/geometry-main.co>`_
reads ``origin().x`` from a separately compiled library.

An unsupported concrete export is
diagnosed at its declaration. Ordinary source imports still support
the full set of types the backend can lower within one object.

For calls that use the runtime, pass the target's
``libcloth_runtime.a`` after the objects on the linker command line.
The `Shuttle build command <../../../Shuttle/README.rst>`_ selects the
archive and system libraries automatically.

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
is local to the object. See the `two source files
<../../../Compiler/Tests/Frontend/Driver/Inputs/imported-calls/>`_.

Native code can call top-level functions in the same file
or in an imported file. Positional and named arguments run in written
order. Omitted defaults run next, in parameter order, and can read
earlier parameters. Helpers accept and return the native local value
types described below. Array parameters and results have independent
cells. Copying a class reference preserves the object's identity.

In a `pipeline <../../language/expressions/Pipelines.rst>`_, the input
runs before the receiving call. The `native evaluation order test
<../../../Compiler/Tests/Frontend/Driver/pipeline.co>`_ checks both
the argument order in `LLVM IR <../internals/Backend.rst#lowering-pipelines>`_
and the program's exit status.

Calls to generic functions and directly selected methods use the concrete
types inferred or written at the call. A numeric bound can use the
standard library's ``Number``. Arithmetic uses the
concrete integer width and signedness, floating-point operation, or selected
operator body. See `generic types and functions <../../language/types/Generics.rst>`_.

A function can also return a concrete numeric value as ``Number``. Passing that
value to a ``Number`` parameter preserves its concrete type for ``is`` checks.
Two boxed primitives compare equal when their concrete types match and their
values compare equal under that type's ``==`` operator, even if their bounds
differ.

A plain signed 32-bit ``int`` fits directly in the interface handle. Other
primitive numbers share an immutable box while copies of the same type
and bit pattern are live. The last release removes the box from the
lookup table and makes its slot reusable. Boxing a constrained local
keeps a snapshot of its value and both bounds alive for as long as the
snapshot is used. See the `compiled lifetime checks
<../../../Compiler/Tests/Frontend/Driver/number-lifetime.co>`_.

A class that implements ``Number`` uses its existing object handle.
When both operands hold class
instances, ``==`` and ``!=`` use the concrete left receiver's public
`comparison operators <../../language/expressions/Operators.rst#default-equality>`_.
See the `boxing example
<../../../Compiler/Tests/Frontend/Driver/Inputs/boxed-number.co>`_ and
`Querying the Constrained state
<../../language/statements/Bindings.rst#querying-the-constrained-state>`_.

For a virtual or interface call, the receiver's concrete class supplies
the implementation. The type at the call site supplies the argument
names and defaults. A class can inherit an interface's default body.
The `method dispatch example <../../../Compiler/Tests/Frontend/Driver/Inputs/method-dispatch.co>`_
calls the same two objects through both a base class and an interface.

A state call uses the active states of the instance after evaluating its
arguments. An unqualified call requires exactly one active implementation.
When two active states provide the method, a call such as
``player::Playing::status()`` selects one explicitly. All aliases observe
state entries and removals on the same instance.
See `named states <../../language/objects/States.rst>`_.

A helper can return several values. For example, ``int low, int high =
bounds()`` receives both results from one call. Use ``_, high = bounds()``
to retain only the second. A deferred block runs again each time a bound
name is read. See `calls and results <../../language/expressions/Calls.rst>`_
and the `linked evaluation-order example
<../../../Compiler/Tests/Frontend/Driver/Inputs/call-results.co>`_.

Local values
------------

The scalar types accepted for helper arguments can also be stored in
locals, including nullable values. Native string locals accept literals,
copies, and conditional results. In the `string size example
<../../../Compiler/Tests/Frontend/Driver/Inputs/string-size.co>`_, ``text::size``
returns 0 for ``""`` and 5 for ``"Cloth"``. See `data providers
<../../language/expressions/Access.rst#data-providers>`_ for how Unicode is counted.

A struct local can contain scalars, strings, numeric ranges, and nested
structs, including nullable forms of these fields. It can also contain
both fixed-size and growable array fields. Copying a struct with an
``int[2]`` field and an ``int[]?`` field copies both sets of elements and
preserves the nullable field's presence. See the `mixed array field example
<../../../Compiler/Tests/Frontend/Driver/Inputs/mixed-array-fields.co>`_. Native enum
payloads can use scalar and string literals, fixed-size and growable
array literals, and structs built from them. A nullable payload field can
default to ``null``. With ``int[] numbers = [7, 42]`` as a case default,
changing a local copy leaves the next read of ``numbers`` equal to
``[7, 42]``. See the `growable enum payload example
<../../../Compiler/Tests/Frontend/Driver/Inputs/enum-growable-payload.co>`_.
A ``Number`` payload preserves the concrete numeric type and value of its
initializer, including inside a struct or fixed array. See the
`numeric payload example <../../../Compiler/Tests/Frontend/Driver/enum-number-payload.co>`_.
For field assignment and copying, see `Structs
<../../language/types/Declarations.rst#structs>`_. For byte sizes and
field offsets, see `Aggregate storage layout <../storage/Aggregates.rst>`_.

Native code supports guarded field reads on nullable structs, including
chains such as ``box?.sample?.value``. See `guarded field reads
<../../language/expressions/Access.rst#guarded-field-reads>`_.

Class references
----------------

Fixed-size and growable arrays can hold class references. Copying an
array preserves each object's identity. The `class array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/class-array-copy.co>`_ constructs
two instances at one call site and uses ``===`` to check which one each
array holds after replacement.

Native code can call primary and secondary constructors for classes with
stored fields and inherited classes. Class and interface
references share the same eight-byte handle on both target widths.
You can call directly selected class methods, test a reference with
``is``, and delete through a class or interface alias. The `linked
construction and deletion example <../../../Compiler/Tests/Frontend/Driver/Inputs/class-lifetime.co>`_
shows inherited field access and destructor order. For calls that can
invalidate their own receiver, see `Object ownership
<../../language/objects/Ownership.rst>`_.

Generic class and struct fields use their concrete element types. Calling
a struct method on a mutable local, a stored field, or a cell in a fixed
or growable array can change that value. An earlier copy keeps its own
fields. On a nullable struct, a guarded call changes the stored payload
only when it is present.
See the `generic struct and class example <../../../Compiler/Tests/Frontend/Driver/Inputs/generic-specialization.co>`_.

Fixed-size arrays
-----------------

Native code supports indexed reads and writes on rectangular fixed-size
integer array locals. For example, ``int[2][3]`` holds two rows of three
integers, and ``rows[1][2] = 7`` updates the last cell. See `rank and
extents <../../language/types/Arrays.rst#rank-and-extents>`_ for dimension
order and `indexing and updates
<../../language/types/Arrays.rst#indexing-and-updates>`_ for evaluation order.

Copying a struct with a fixed-size array field copies its cells. In the
`field copy example <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-fields.co>`_,
changing a cell in the original leaves the copy intact. A field declared
as ``int[2]? cells`` can also be cleared with ``sample.cells = null``.
An earlier copy keeps both its presence and its cells. The
`enum payload example <../../../Compiler/Tests/Frontend/Driver/Inputs/enum-aggregate-copy.co>`_
shows this with a struct read from an enum case.

Native fixed-size arrays can themselves hold structs with fixed-size
array fields, including nullable fields. You can replace an indexed
struct, change a cell through ``rows[i].cells[j]``, or iterate the
structs by value. The `array of structs example
<../../../Compiler/Tests/Frontend/Driver/Inputs/array-of-structs.co>`_ replaces a
row and returns 42 from the saved array.

Fixed-size arrays support ``==`` and ``!=`` across one or more dimensions.
For example, a two-by-three integer array compares unequal to a three-by-two
array holding the same six values. Supported cell types are integers,
booleans, characters, floats, numeric ranges, enums and structs. Struct
cells use an applicable ``==`` or compare their stored fields. Cells can be
nullable, as in ``int?[2][3]``, ``Range<int>?[3]`` and the ``Point?[2]`` rows
in the `struct equality example <../../../Compiler/Tests/Frontend/Driver/struct-default-equality.co>`_.
See `array equality
<../../language/expressions/Operators.rst#array-equality>`_ for comparison
rules and `arrays <../../language/types/Arrays.rst>`_ for copying, indexing,
and updates.

Native locals can hold a whole nullable fixed-size array, as in
``int[2]? pair = null``. Use ``== null`` or ``!= null`` to test presence,
or select an array with ``pair ?: [0, 0]``. Native ``==`` and ``!=`` also
compare two array values when either or both are nullable. Two absent
arrays compare equal. Two present arrays compare by shape and cells.
See `nullable arrays
<../../language/types/Arrays.rst#nullable-arrays>`_.

Native arrays also support nullable fixed-size rows. You can copy,
replace, or clear individual rows and iterate them with a nullable row
binding. The `nullable row example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-array-rows.co>`_ returns
42 from a saved row after clearing it in the original array.

.. _growable-integer-arrays:
.. _growable-scalar-arrays:

Growable array locals
---------------------

Native code supports one-dimensional growable locals with ``bool``,
``char``, ``typeinfo``, floating-point, integer, enum, ``std::Range<T>``,
class-reference, or function elements, including nullable forms.
The `nullable cell example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-cells.co>`_
inserts 42 between ``null`` and zero, then removes and returns it.
Arrays support every `floating-point width
<../../language/types/Types.rst#floating-point-widths>`_ and every integer
width, including the target-sized ``isize`` and ``usize``.

The `typeinfo array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-scalar-array-values.co>`_
appends ``int<42>::type`` and copies the array. After the original element
is replaced, ``saved[1]::width`` still returns 42.

The `callback array example <../../../Compiler/Tests/Frontend/Driver/growable-function-arrays.co>`_
stores named functions with matching signatures. It calls a saved element after
replacing the original and passes callbacks to a generic variadic function.

One-dimensional and rectangular growable arrays can also hold structs
with fixed-size or growable array fields, including nullable fields.
Copying the array copies those fields recursively. The `struct cell example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-struct-cells.co>`_
converts a ``Row[][]`` to a fixed-size matrix and updates the original.
The fixed-size copy retains its field values.

Rectangular locals such as ``int[][]`` and ``int[][2]`` can store rows
with a common inner shape. Copying a matrix gives the destination its
own row buffers. You can update one cell with ``rows[r][c] = value``
or assign a whole row of the established length. The `linked example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-rectangular-array.co>`_
also copies a three-dimensional array and grows a matrix from empty rows.

A growable array can hold nullable rows. For example, ``int[]?[]``
accepts both ``null`` and a present empty row. Copying the array preserves
each row's presence and gives every present row its own buffer. See the
`growable nullable row example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-nullable-rows.co>`_.

Use ``append``, ``insert``, ``removeAt``, ``clear``, and ``reserve`` on a
mutable local. Read the length with ``::size`` and read or update
individual cells by index. Assignment copies the elements. A growable
array and a fixed-size array with the same element type can compare
equal. See `growable arrays <../../language/types/Arrays.rst#growable-arrays>`_
and `array equality <../../language/expressions/Operators.rst#array-equality>`_.

Link ``Compiler/Runtime/src/array.c`` and ``Compiler/Runtime/src/errors.c`` with the emitted
object. The `growable array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array.co>`_ appends a second
element and returns it as the process status, 42. The `insertion and
removal example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-mutations.co>`_
returns 42 after clearing and reusing the same array.
The `scalar array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-scalar-arrays.co>`_
removes a NUL character, compares both signs of floating-point zero, and
returns the removed floating-point value as exit status 42.

.. _integer-range-membership:
.. _integer-range-comparisons:

Range membership and comparison
-------------------------------

Native membership (``value : range``) accepts signed and unsigned integers
of every Cloth width, including ``isize`` and ``usize``, and all
floating-point widths. A range can be written inline, stored in a local
or struct field, or passed to a function. Comparing a number and a range
with ``==`` tests membership in either order. See the
`floating-point example <../../../Compiler/Tests/Frontend/Driver/Inputs/float-range-membership.co>`_
and `Ranges and membership
<../../language/expressions/Operators.rst#ranges-and-membership>`_.

Native code supports ``==`` and ``!=`` between two ranges with the same
integer or floating-point endpoint type, including nullable ranges.
The `float range equality example <../../../Compiler/Tests/Frontend/Driver/float-range-equality.co>`_
compares ranges at 16, 32 and 64 bits. Test a nullable
range with ``bounds == null`` or ``bounds != null``, or
use ``?:`` to select a fallback range. The `nullable range example
<../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-integer-range.co>`_ returns 42.

Loop sources
------------

Native ``for`` loops accept integer and floating-point ranges, fixed-size
arrays with supported element types, and `growable array locals`_.
A rectangular array yields a writable copy of each row. The `growable
array traversal example <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-traversal.co>`_
returns 42 while clearing the source inside the loop. See `array iteration
<../../language/statements/ControlFlow.rst#array-iteration>`_.

Write ``for (int n <- 13..16)`` to iterate a range directly, or bind
``def numbers := 13..16`` and use
``for (int n <- numbers)`` for each traversal. The `stored range example
<../../../Compiler/Tests/Frontend/Driver/Inputs/stored-integer-range-loop.co>`_
compiles to an object and returns 42 when linked and run.
Floating-point loops support every counter width. For fractional
steps and their rounding behavior, see `floating-point ranges
<../../language/statements/ControlFlow.rst#floating-point-ranges>`_.

Source checks and native code
-----------------------------

Checking a file examines function bodies throughout its imports. Emitting
an object starts at ``main`` and follows calls to the helpers used by that
program. A library declaration can therefore pass source checking even
when a native caller cannot use it.

The native collection example updates ``list[0]``,
visits its snapshot while clearing the list, and exits with status 42.
See the `collection consumer <../../../Compiler/Tests/Frontend/Driver/Inputs/stdlib-collections.co>`_
and the `standard library guide <../../../Compiler/Stdlib/README.rst>`_.

Runtime dependencies
--------------------

Include the runtime sources for the operations your program uses in the
C compiler's link command. For the effects of printing and exiting, see
`Console functions, exit, and primitive methods <../../language/expressions/Builtins.rst>`_.

* The standard-library console functions, formatting, string comparison and methods, Unicode
  character methods, and UTF-8 decoding use `Compiler/Runtime/src/text.c
  <../../../Compiler/Runtime/src/text.c>`_, the `float formatter
  <../../../Compiler/Runtime/src/float_format.c>`_, the custom-width arithmetic
  below, the array and error runtimes, and the
  bundled `utf8proc source <../../../Compiler/ThirdParty/utf8proc/utf8proc.c>`_.
  Compile these sources with ``-IRuntime/include``, ``-IThirdParty/utf8proc``
  and ``-DUTF8PROC_STATIC``. The numeric and metadata runtime checks also use
  the error reporter.
* Custom-width float arithmetic, comparisons, conversions and formatting
  use `float.c <../../../Compiler/Runtime/src/float.c>`_,
  `integer.c <../../../Compiler/Runtime/src/integer.c>`_ and the error runtime.
  Exponentiation also uses `float_power.c <../../../Compiler/Runtime/src/float_power.c>`_.
* File and directory access uses `Compiler/Runtime/src/files.c <../../../Compiler/Runtime/src/files.c>`_
  with the object, array, text and error runtimes. Destroying a file or
  directory search closes any handle it still owns. The runtime also
  closes handles when the process releases its live objects.
* Both forms of ``std::exit`` use `Compiler/Runtime/src/process.c <../../../Compiler/Runtime/src/process.c>`_.
  The packaged runtime also includes the
  `exit diagnostic <../../../Compiler/Runtime/src/process_diagnostic.c>`_,
  the `Diagnostics renderer <../../../Compiler/Diagnostics/src/cde/render.c>`_ and
  `Musubi <../../../Compiler/ThirdParty/musubi/src/musubi_impl.c>`_. When compiling
  those sources directly, add ``-IRuntime/include``, ``-IDiagnostics/include``,
  ``-IThirdParty/musubi`` and ``-DMU_API=``. An optional string message goes to
  standard output before the process exits. See `Ending the process
  <../../language/expressions/Builtins.rst#ending-the-process>`_ for the byte
  and newline behavior.
* Numeric binding constraints, integer division and remainder checks, negative
  integer exponent checks, shift count checks, float-to-integer conversion checks, floating-point
  range endpoint and step checks, array bounds checks, range steps that can stall,
  and ambiguous reference equality use
  `Compiler/Runtime/src/errors.c <../../../Compiler/Runtime/src/errors.c>`_.
* `Function and method guards <../../language/expressions/Calls.rst#function-and-method-guards>`_
  and `type guards <../../language/types/Declarations.rst#struct-and-class-guards>`_
  use `preconditions.c <../../../Compiler/Runtime/src/preconditions.c>`_ and
  the same `diagnostic renderer <../../../Compiler/Runtime/src/process_diagnostic.c>`_
  as ``std::exit``. Type guards also use `object.c
  <../../../Compiler/Runtime/src/object.c>`_ to check owners.
  Rebuild the runtime and objects that pass guard locations when upgrading
  from the previous text-only runtime reports. These locations now carry
  source excerpts.
* Growable arrays use `Compiler/Runtime/src/array.c <../../../Compiler/Runtime/src/array.c>`_
  for allocation, copying, and release, and `Compiler/Runtime/src/errors.c
  <../../../Compiler/Runtime/src/errors.c>`_ for capacity, allocation, bounds, and length errors.
  Rectangular growable arrays also use `Compiler/Runtime/src/array_rows.c
  <../../../Compiler/Runtime/src/array_rows.c>`_ to manage the row buffers.
* Boxed numeric type tests and equality, class allocation, access, deletion,
  method and state dispatch, and struct methods that check their receiver's
  owning object use `Compiler/Runtime/src/object.c
  <../../../Compiler/Runtime/src/object.c>`_. Pass ``-IRuntime/include`` when
  compiling the runtime from the repository root. Classes with growable
  array fields or growable state payloads also use the array runtime.
* When a `range counter <../../language/statements/ControlFlow.rst#integer-ranges>`_
  is wider than the target pointer, ``*=``, ``/=``, and ``%=`` steps also
  need `Compiler/Runtime/src/integer.c <../../../Compiler/Runtime/src/integer.c>`_.
* Counting leading or trailing zero bits on an integer wider than 64 bits
  also uses `Compiler/Runtime/src/integer.c <../../../Compiler/Runtime/src/integer.c>`_.
* On Unix, floating-point remainder and exponentiation can require the
  platform math library. Put ``-lm`` after the object file when linking.
