.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Lowering a checked program
==========================

For a program whose ``main`` calls an imported ``identity``, one object
contains both functions. ``main`` has external linkage and the helper has
internal linkage. `ProgramLowering.run
<../../../Compiler/Backend/src/program_lowering.co>`_ starts with the
checked entry point and follows selected calls. Declaring each LLVM
function before lowering its body lets recursive calls use the same
declaration. See the `object-file example
<../driver/Objects.rst#functions-in-another-file>`_.

The `entry point code <../../../Compiler/Backend/src/program/entry.co>`_
wraps a Cloth ``main`` when it takes arguments or needs a different
return type for the native entry point. For a library, it queues the
exported functions and their default argument helpers.

Each `FunctionLowering <../../../Compiler/Backend/src/lowering/function.co>`_
borrows the module's LLVM builder for one body. For an ordinary function,
it `binds the parameters <../../../Compiler/Backend/src/lowering/parameters.co>`_,
checks the precondition if present and lowers the body.

On entry to a block, the lowerer saves a mark in both the
`BindingTable <../../../Compiler/Backend/src/lowering/storage/bindings.co>`_
and the `OwnershipStack <../../../Compiler/Backend/src/lowering/ownership/scope.co>`_.
At the end of the block it releases owners in reverse order and restores
the previous bindings. An `early return
<../../../Compiler/Backend/src/lowering/returns.co>`_ emits cleanup for
that exit while keeping the stack intact for other branches.

LLVM bindings
-------------

Lowering code calls the typed methods on `LoweredModule
<../../../Compiler/Backend/src/lowered_module.co>`_. The implementations
in ``src/module/`` share a `ModuleContext
<../../../Compiler/Backend/src/module/context.co>`_ that owns the LLVM
handles and records the first lowering failure. Check that each reference
belongs to this context before passing its handle to LLVM.

These methods can run in a separately compiled consumer. Keep functions
called across the native library boundary in the `Backend entry file
<../../../Compiler/Backend/src/api.co>`_. Only the provider compiles the
C bodies in ``src/llvm/``.

For example, ``LoweredModule.jump`` delegates to the `control flow code
<../../../Compiler/Backend/src/module/control_flow.co>`_. It checks the
destination block and calls ``buildJump`` in the entry file. That function
calls the `LLVM binding <../../../Compiler/Backend/src/llvm/control_flow.co>`_,
which uses `currentFunction <../../../Compiler/Backend/src/llvm/checks.h>`_
to check that the insertion block can still take a terminator. It returns
the block that emitted the branch so a later phi node can use the
correct predecessor.

LLVM reference buffers
----------------------

Each module context owns two reusable
`native buffers <../../../Compiler/Support/src/api.co>`_.
The `function ABI <../../../Compiler/Backend/src/function_abi.co>`_ uses
the `reference buffer bindings <../../../Compiler/Backend/src/llvm/core.co>`_
to pack LLVM references as arrays of host pointers, even when compiling
for a different target width. LLVM owns the types and values those
pointers refer to. The buffers own only the storage.

Check each reference against the module's context before filling the
array. Pass the address to one synchronous LLVM operation and finish
using it before reusing the buffer. An empty list always passes a null
pointer. `Dispatch tables <../../../Compiler/Backend/src/module/objects.co>`_
need methods and rows at once, and `indirect calls
<../../../Compiler/Backend/src/module/functions.co>`_ need arguments
and their types at once. Use the second buffer for the other array,
as in the `backend test
<../../../Compiler/Tests/Backend/Inputs/bootstrap_llvm.co>`_.

The `native helper <../../../Compiler/Support/include/cloth/native_buffer.h>`_
receives a stable handle and reserves space in bytes using the element
count and host element width. The allocation can move. Initialize every
element before reading it, including the words used to pack a floating
constant. If growth fails, the owner keeps the previous allocation.
Its destructor releases the largest allocation when the module leaves
scope. The `buffer test <../../../Compiler/Tests/Backend/native-buffer.test>`_
checks reuse, overflow and recovery after a failed resize.

The module's builder can also emit C adapter bodies and floating-point
helpers. Save the caller's insertion block before switching functions
and restore it before returning. Lowering appends at the end of a block.
The target layout and LLVM strings such as normalized target triples
have local owners that release them when setup finishes.

The `C interop pass <../../../Compiler/Backend/src/c_interop.co>`_ owns
a separate pair of buffers for the duration of the pass. The first
holds Clang's argument pointers. Clear them before the input snapshot
expires. Between launches, the `C adapter
<../../../Compiler/Backend/src/llvm/c_binding.co>`_ uses that space for
the call arguments and then for each attribute list.

On Windows the second buffer holds the quoted command and its UTF-16
conversion. Once Clang exits, the `Clang driver
<../../../Compiler/Backend/src/clang_driver.co>`_ reads the bitcode into
that buffer on every platform. LLVM borrows the bytes through a scoped
view. Destroy the view before reusing the buffer for another file.
Use the current byte count, excluding the trailing NUL, even if a
previous file required more space.

Separate compilation
--------------------

The `export selection pass
<../../../Compiler/Backend/src/native/exports.co>`_ reads the library
entry units from the checked program. A named library seeds the lowering
queue with its concrete public functions at file or namespace scope and
their default argument thunks. Functions enter the queue in qualified
name order. Overloads keep their declaration order. Private helpers and
ordinary source imports enter the queue when reached. A call to another
native library creates an external LLVM declaration. Generic instances
continue to use the requesting object's specialization cache.

The consumer also lowers methods and destructors of imported classes.
Only the provider compiles their C preamble. When a concrete member of
a public type directly calls a private C binding in the library entry
file, the provider defines a hidden ``cloth_private_v1`` symbol. Both
objects record its signature so Shuttle can check the link. Cloth
callers cannot import the binding. The `NativeBuffer test
<../../../Compiler/Tests/Frontend/Driver/native-buffer.co>`_ links a
separate consumer and checks that all three raw imports fail.

The `symbol encoder <../../../Compiler/Backend/src/native/symbols.co>`_
builds the ``cloth_v1`` link name from the module, namespaces, function
name and checked signature. The `shared encoding routines
<../../../Compiler/Backend/src/native/encoding.co>`_ write normalized
identifiers as UTF-8 hex components. Parameter and result types record
the checked base name, integer or floating width and nullability.
A `struct result <../../../Compiler/Backend/src/native/structs.co>`_
also records the concrete type arguments, target size and alignment,
and each field's normalized name, type and byte offset in declaration
order. Shuttle can detect a field swap even when the total size and
alignment stay the same.

A default thunk adds its parameter index to the link name. The same
overload stays addressable after source relocation, declaration
reordering or a parameter rename. The `native module pass
<../../../Compiler/Backend/src/native_module.co>`_ adds parameter names,
optional markers and default pointer sources to the link name for the
interface record. It sorts these entries together with the `constant
signatures <../../../Compiler/Backend/src/native/constants.co>`_ in each
module, then sorts the module records. String constants keep their
original UTF-8 bytes.

Changes to the checked signature or calling convention require rebuilding
consumers. ABI changes to encoding or value representation require a
new version of the link name. The `separate-compilation regression
<../../../Compiler/Tests/Frontend/Driver/native-library.test>`_ checks symbol
bindings and relinks an existing consumer object with a changed provider.

Types and the target
--------------------

``LoweredModule`` creates an LLVM target machine using the toolchain's
triple. On x86 the requested width selects the architecture while retaining
the platform and ABI. Before lowering the entry point, the backend sets
the module's triple and data layout and checks LLVM's pointer width and
integer allocation and alignment with `checkLayout
<../../../Compiler/Backend/src/llvm/target.co>`_.
Target-dependent widths such as ``usize`` must agree at both ends of the
`frontend handoff <Frontend.rst#the-checked-program>`_.

`TypeLayouts <../../../Compiler/Backend/src/program/types.co>`_ keeps
the value type, storage type and shape witness positions together for
each struct specialization. Internal direct calls pass local values.
A fixed-size array travels as a snapshot of its cells. The storage type
of a struct determines field offsets.
A nullable scalar carries its presence information so a present zero
survives storage and a call. A fixed-size array local stores its elements
at the checked stride. See `LLVM value types
<../../../Compiler/Backend/src/value_types.co>`_, `integer layout
<../storage/Integers.rst>`_, and `aggregate layout <../storage/Aggregates.rst>`_.

The 16-, 32- and 64-bit floating-point types keep their LLVM ``half``,
``float`` and ``double`` representations. Other widths use ``iW`` at the
effective width W. The `constant evaluator
<../../../Compiler/Frontend/src/semantic/constants/floats.co>`_ stores the
exact bits for these types. It shares the `software arithmetic
<../../../Compiler/Runtime/src/float.c>`_ with generated programs.

The `scalar operators <../../../Compiler/Backend/src/llvm/scalar.co>`_
select integer, floating-point or pointer instructions from the operand
type. Integer division and remainder share the `divisor checks
<../../../Compiler/Backend/src/llvm/scalar/guards.h>`_ used by range
steps. For a `float-to-integer cast
<../../../Compiler/Backend/src/llvm/scalar/casts.co>`_, lowering checks
whether truncation toward zero will produce a value that fits the
destination. Both paths branch to a runtime failure before an invalid
operation can produce LLVM poison.

`Custom float lowering <../../../Compiler/Backend/src/lowering/numerics/software_float.co>`_
passes the address of each operand and its width to the runtime.
A conversion also supplies both numeric kinds. For example,
``int<14>`` and ``float<14>`` both use ``i14``, but converting the integer
1 requires encoding a floating-point exponent. The runtime keeps a
separate binary scale and integer significand. Addition can discard an
operand too small to affect rounding before aligning the significands.
Division keeps an extra quotient bit and tests the remainder to identify
exact ties. See the `format checks
<../../../Compiler/Tests/Frontend/Driver/Inputs/float-formats.c>`_ and
`maximum-width example <../../../Compiler/Tests/Frontend/Driver/maximum-float.co>`_.

Custom-width arithmetic, comparisons and numeric casts use stack buffers
sized from the operand and result widths. Addition aligns one operand
in place and reuses its buffer for the sum. Division writes the quotient
over the dividend. Remainder reuses the same three buffers for every
modular product, so a large exponent gap does not increase scratch space.
Each call owns its buffers, including calls nested inside exponentiation.
At 65,536 bits the largest operations use about 80 KiB of scratch arrays,
in addition to the caller's storage.

The `allocation test <../../../Compiler/Tests/Frontend/Driver/float-scratch.co>`_
rejects heap allocations in the arithmetic helpers from the first call.

Lowering bit slices
~~~~~~~~~~~~~~~~~~~

`readBits <../../../Compiler/Backend/src/lowering/expressions/access.co>`_ uses
the `checked slice <Frontend.rst#checking-bit-slices>`_ to evaluate the
base once. If evaluation terminates, lowering stops there. Otherwise
the value supplies an ``iN`` bit pattern. Integers and software floats
already have this representation. Native floats use a same-width
``bitcast``. For a K-bit slice starting at bit L, a logical right shift
by L brings that bit to position zero and ``trunc`` keeps K bits.
Omit the shift when L is zero. A full-width read needs neither operation.
The `freestanding test
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-freestanding.co>`_
checks the instructions and links without the Cloth runtime.

For a `single assignment <../../../Compiler/Backend/src/lowering/assignments/single.co>`_,
``destination`` captures the containing storage before the right side runs.
The `array access code
<../../../Compiler/Backend/src/lowering/arrays/place.co>`_ can refresh a
direct cell from its saved index if the buffer moved. For multiple
assignment, `receive <../../../Compiler/Backend/src/lowering/assignments/distribution.co>`_
saves the results first and then selects each destination in order.
Both paths call `storeBits <../../../Compiler/Backend/src/lowering/storage/stores.co>`_.

A partial write reads the current value at the refreshed address. It
zero-extends both the K-bit replacement and a K-bit all-ones mask to
N bits, then shifts both left by L. The result is
``(current & ~mask) | replacement`` using those shifted operands.
This preserves any changes to other bits made by the right side or an
earlier destination. A full-width write skips the load and merge.
Lowering converts the bits back to the storage type, restores nullable
wrapping if needed and sends the whole value through the usual store
and mutation checks. See the `storage tests
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-storage.co>`_.

On 32-bit x86, loading a signaling NaN through x87 can quiet it before
the bitcast. `FloatBitReads <../../../Compiler/Backend/src/module/scalar.co>`_
records bit reads on 32-bit targets. Once all bodies have finished using
their saved LLVM values, ``finishBitReads`` calls
`foldFloatLoads <../../../Compiler/Backend/src/llvm/scalar/bits.co>`_. On x87
targets it replaces eligible loads, including a nullable payload, with
integer loads at the original load site. Other floating-point uses share
the same bits through a bitcast. Volatile and atomic loads are excluded.
The calling convention is unchanged. See the
`limits on passing NaNs
<../../language/expressions/Operators.rst#reading-integer-and-floating-point-bits>`_
and the `round-trip tests
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-writes.co>`_.

Decimal conversion
~~~~~~~~~~~~~~~~~~

The `decimal converter <../../../Compiler/Runtime/src/float.c>`_ reuses three
stack buffers for powers of five, products and quotients. Each call owns
its buffers, so a nested conversion preserves the outer digits. Precision
determines the buffer sizes. Each buffer holds at most 16,384 32-bit words
(64 KiB). Separate space holds the input, rounding bounds and decimal
digits. The public integer operations keep their 4,096-word limit.

For long literals the parser rounds both ends of the interval represented
by a prefix. If the results disagree, it reads more digits. The parser
accounts for any nonzero suffix when an endpoint falls exactly halfway
between two values. The converter reports an error if a result needs
more precision than the bounded workspace can supply.

The `text formatter <../../../Compiler/Runtime/src/text.c>`_ borrows digits
while the converter is active and writes the final string in one allocation.
For a very large integer expansion the binary words and decimal digits
share that allocation. The conversion consumes words from the front and
writes digits from the back. The C function ``clothFloatDecimal`` still
returns independently owned digits for callers that need to keep them.
The `decimal allocation test
<../../../Compiler/Tests/Frontend/Driver/decimal-scratch.test>`_ counts
allocations from the first call and round-trips the largest finite
65,536-bit value.

Integer formatting
~~~~~~~~~~~~~~~~~~

The `integer formatter <../../../Compiler/Runtime/src/text.c>`_ shares one
conversion path across ``::str``, ``toStringRadix`` and integer fields in
``std::format``. Each call copies the magnitude into a stack buffer sized
from the integer width and radix. For bases 2, 4, 8, 16 and 32, the
significant bit count gives the exact digit count. The formatter writes
those digits directly into the result. For other bases the quotient
shrinks at the front of the buffer as digits fill it from the back.

At 65,536 bits the scratch buffer takes 8 KiB for power-of-two bases,
21,846 bytes for decimal and at most 64 KiB for any supported radix.
Signs, prefixes and padding go directly into the returned string, so
field width and precision do not increase stack usage. The
`integer allocation test
<../../../Compiler/Tests/Frontend/Driver/integer-scratch.test>`_ checks
one allocation per nonempty result and none for an empty field. It runs
both the 19-digit and 9-digit decimal paths on hosts with 128-bit integers.

Strings and arrays
~~~~~~~~~~~~~~~~~~

A string value holds a data pointer, a target-sized UTF-8 byte length,
and a storage owner. A literal's bytes live in a private constant global
and its owner is null. For a string ``::size`` query, lowering
counts UTF-8 leading bytes up to the stored length, so an embedded zero
counts as a character. See `string lowering
<../../../Compiler/Backend/src/lowering/text/string_value.co>`_ and its `linked tests
<../../../Compiler/Tests/Frontend/Driver/string-size.test>`_.

The `text runtime <../../../Compiler/Runtime/src/text.c>`_ measures joins
and UTF-8 encodings before writing into the result's storage.
The encoder reserves three extra bytes because
``utf8proc_encode_char`` needs four writable bytes even for a final ASCII
character. Only the encoded bytes count toward the string length.

The `standard library's string methods
<../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_ map case
and choose non-overlapping matches in Cloth. A private writer runs the
same loop twice for a changed result. The first pass counts UTF-8 bytes.
The second encodes scalars and copies replacement strings directly into
one allocation. Case conversion copies an unchanged prefix as a single
slice and reuses the input if no scalar changes. ``replaceFirst`` joins
two slices and the replacement through string interpolation.

The `writer intrinsics
<../../../Compiler/Backend/src/lowering/text/intrinsics.co>`_ carry the
reservation in a string with an owner and no readable bytes. The runtime
checks each append against the owner's next byte offset and capacity.
Finishing requires a full reservation and seals it against further writes
through any copy. The returned string retains that same owner. The
`transformation test <../../../Compiler/Tests/Frontend/Driver/string-transformations.co>`_
counts both string and array allocations in compiled Cloth code.

``split`` counts non-overlapping matches, reserves the result array and
retains views into the original string. A character separator needs at
most four bytes on the stack. ``encodeUtf8`` copies the stored bytes once
into an independent mutable array.

For a checked ``FormatCall``, `format lowering
<../../../Compiler/Backend/src/lowering/text/format.co>`_ evaluates the
arguments in source order and validates the pattern before rendering.
A private byte array holds the growing result, including room for the
string owner. The `pattern writer
<../../../Compiler/Backend/src/lowering/text/writer.co>`_ copies literals,
collapses ``%%`` and writes numeric fields into that storage.
Text width and precision count Unicode scalars. A custom ``::str`` runs
once per field. Its result stays live through the append. Finishing
transfers the allocation to the returned string and clears the array so
its cleanup cannot free the result.

The `interpolation pass
<../../../Compiler/Backend/src/lowering/text/interpolation.co>`_ evaluates
each part in source order and retains its text until the join. It can
borrow a struct receiver for ``::str``. Console arguments are evaluated
as values. A null value contributes an empty string to console output
and ``"null"`` to an interpolated string.

Array interpolation uses the same output buffer operations as
``std::format``. Built-in numeric and character formatters can read the
original array. A custom formatter can modify later elements through an
alias, so lowering takes a snapshot first.
The `compiled output checks
<../../../Compiler/Tests/Frontend/Driver/runtime-output.co>`_ count
allocations for formatting, printing, splitting and encoding. The
ordinary variadic library implementation still uses retained pattern
slices and a final join. The `construction test
<../../../Compiler/Tests/Frontend/Driver/text-construction.test>`_
releases the pattern before reading those slices.

Console input grows the string's storage while the reader has exclusive
access. It validates the bytes before returning a string and releases
them on failure. Once a string can have views, its storage stays at a
fixed address. The `string lifetime test
<../../../Compiler/Tests/Frontend/Driver/string-lifetime.co>`_ keeps a
slice of a resized line across 4,095 subsequent reads.

A fixed array field has two LLVM representations. An SSA struct value
holds the cells inline. A mutable struct slot uses the checked field
offsets and a descriptor pointing to a buffer allocated for that slot.
``readSlot`` takes a value snapshot and ``writeSlot`` writes
the cells into the destination's buffer. Whole-struct assignment therefore
preserves a cell address already captured for an indexed write or a
scalar borrow from a local struct. See
`aggregate loads and stores <../../../Compiler/Backend/src/lowering/storage/aggregates.co>`_,
`array storage <../storage/Aggregates.rst#array-storage>`_, and the
`linked field tests <../../../Compiler/Tests/Frontend/Driver/fixed-array-fields.test>`_.

A nullable fixed-size array field has a presence byte for its current
value and a separate shape witness in the enclosing struct. Clearing
the field preserves the last known dimensions. Whole-struct copies
carry that history along with the current fields. A presence proof
lets an indexed write address the destination's backing buffer directly.
See `array storage <../storage/Aggregates.rst#array-storage>`_ for the
placement of the witness and the distinction between an absent field
and a present array with an empty dimension.

A fixed array's addressable buffer uses LLVM's target size and
alignment. A struct element occupies its storage stride there, including
its array field descriptors. In the SSA value, that same element holds
the field cells inline. When the representations differ, ``copyBuffer``
traverses the dimensions with counted loops and loads or stores each element's fields. A zero
extent skips the element traversal. Initialization allocates a
buffer for each nested array field and uses the surrounding
indices to give each struct element its own cells. See the `buffer copy
implementation <../../../Compiler/Backend/src/lowering/arrays/storage.co>`_ and
`array of structs tests <../../../Compiler/Tests/Frontend/Driver/array-of-structs.test>`_.

For ``rows[r][c]``, `readIndex
<../../../Compiler/Backend/src/lowering/arrays/access.co>`_
checks ``r`` against the row count before evaluating ``c`` and checking it
against the column count. A read from an immutable local can address
the element directly. If a subscript can
reassign a mutable local, lowering captures the receiver's value before
evaluating that subscript. The `rectangular array driver test
<../../../Compiler/Tests/Frontend/Driver/rectangular-array.test>`_ exercises both
evaluation order and bounds failures.

For a nullable fixed-size array, both the physical slot and the SSA
value carry a presence flag alongside their respective buffers. Whole-local
assignment copies the presence byte and the cells. When the frontend
proves the local present, lowering projects the payload to locate
the buffer for an indexed read or write. For iteration and structural
comparison, the `buffer helpers
<../../../Compiler/Backend/src/lowering/arrays/buffers.co>`_ keep the
presence flag alongside the borrowed or captured cells. The `nullable array driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-fixed-array.test>`_ covers
copying, clearing the source during iteration, and indexed side effects.

When the element is a nullable fixed-size row, the addressable element
contains a tagged descriptor. Its SSA value contains a tag and inline
cells. Indexed reads and writes select the row descriptor. Loading the row captures its cells, and storing it copies them
into the selected destination row's backing buffer. For the slot stride
and fixed shape table, see `array storage
<../storage/Aggregates.rst#array-storage>`_.

For a built-in write such as ``cells[i] = value`` on a fixed-size array,
`destination selection <../../../Compiler/Backend/src/lowering/arrays/place.co>`_
locates the buffer and owner. The `indexing helpers
<../../../Compiler/Backend/src/lowering/arrays/indices.co>`_ check the full
subscript before converting it to a target-sized offset. A compound
update reads the cell before evaluating the right-hand side.
A fixed-size local keeps its
address across reassignment. For a fixed-size field inside a growable
array element, the selection carries a reload operation. Before the
store, it uses the saved indices to find the cell in the current buffer
and checks that the growable element still exists. See `address selection
<../../../Compiler/Backend/src/lowering/arrays/place.co>`_, `assignment lowering
<../../../Compiler/Backend/src/lowering/assignments/single.co>`_, the `buffer replacement test
<../../../Compiler/Tests/Frontend/Driver/growable-struct-cells.test>`_, and the `nested assignment test
<../../../Compiler/Tests/Frontend/Driver/rectangular-array-write.test>`_.

Numeric binding constraints
---------------------------

For each constrained local, the checker stores the converted endpoints,
upper-bound inclusion and guard location with the declaration in its
body context. This keeps the correct bounds for each generic instance.
A known out-of-range write produces ``C3144``. When a write still needs a
runtime check, lowering retrieves the bounds for the destination.
See the `recorded bounds
<../../../Compiler/Frontend/src/semantic/checked/constants.co>`_ and the
`constraint checker <../../../Compiler/Frontend/src/semantic/statements/constraints.co>`_.

For a `constrained declaration
<../../../Compiler/Backend/src/lowering/assignments/declarations.co>`_,
lowering checks the converted initializer before binding the local.
On reassignment, `store <../../../Compiler/Backend/src/lowering/storage/stores.co>`_
checks the converted result just before the write. A grouped write
captures the right-hand values once and checks each destination in write
order. A proven in-range write needs no membership guard. The guard
materializes the endpoints in the destination type and applies
the same comparison used for range membership.
Integer comparisons use the type's signedness. Ordered floating-point
comparisons reject NaN. See the `constraint implementation
<../../../Compiler/Backend/src/lowering/storage/constraints.co>`_ and the
`guard placement and boundary tests <../../../Compiler/Tests/Frontend/Driver/binding-constraints.test>`_.

A writable borrow of a constrained local carries a pointer to a private
constant range. The endpoints use the local's exact LLVM type. A null
range pointer designates unrestricted storage. ``storeValue`` uses the
same membership check for a reference assignment, dereference update,
or individual grouped destination. A write through a borrow also
invalidates the checker's numeric proof for any constrained local it
could have changed. See the `native borrow tests
<../../../Compiler/Tests/Frontend/Driver/constrained-borrows.test>`_.

The local keeps its scalar representation. When a constrained local
converts to ``Number``, `numeric boxing
<../../../Compiler/Backend/src/lowering/numerics/number_box.co>`_ captures its current value and both
endpoints. ``cloth_rt_number_constrain_owned`` packages them with the state tag
and inclusion flag in an immutable snapshot. The ``Constrained`` state
method reads that payload. See the `state definition
<../../../Compiler/Stdlib/StandardLibrary/src/std/numeric.co>`_ and the
`numeric box implementation <../../../Compiler/Runtime/src/object.c>`_.

Each boxing operation that returns a box gives the caller one reference.
The box stores its reference count in its lookup entry. The table shares
a live box by type and bits without keeping it alive. A constrained
snapshot retains its value and each endpoint once, including when the
handles coincide. The last release unlinks the entry under the registry
lock and advances the slot generation before releasing the snapshot's
dependencies. The runtime reuses eight cells for values up to 128 bits
and four for constraints. Larger values and additional live boxes get
individual backing allocations. The `native box tests
<../../../Compiler/Tests/Frontend/Driver/number-boxes.test>`_ exercise
slot reuse, table growth, state queries and the last release of a shared box.

The `copy and disposal helpers
<../../../Compiler/Backend/src/lowering/ownership/buffers.co>`_ visit
``Number`` and ``Object`` handles in locals, fields and array cells.
An ``Object`` can carry the same box after a conversion from ``Number``.
The runtime ignores inline integers and class handles in these helpers.
Class ownership therefore still travels through the separate owner
slot. A conditional result preserves the selected box before cleaning
up its arm. Function arguments borrow their input and each return
transfers a reference to the caller.

.. _growable-integer-locals:
.. _growable-scalar-locals:

Growable array locals
---------------------

The checked mutation selects the runtime call for a growable
local. `Array mutation lowering
<../../../Compiler/Backend/src/lowering/arrays/mutations.co>`_ evaluates the
receiver and each argument in source order. If an argument can move the
buffer, lowering uses the saved destination to refresh the address.
``insert`` passes the captured value in a typed slot. ``removeAt`` supplies
an output slot of the element's LLVM type and loads it after the call.
Both pass a target-sized index and the checked cell stride and alignment.
The runtime checks the index against the current descriptor length, which
also supplies ``::size``. See the `linked mutation tests
<../../../Compiler/Tests/Frontend/Driver/growable-array-mutations.test>`_.

`ArrayLayouts <../../../Compiler/Backend/src/program/arrays.co>`_ shares
cell callbacks, row descriptors and fixed bounds across function bodies.
Copying to fixed-size storage also checks the current length against the
destination extent. See the `runtime call builders
<../../../Compiler/Backend/src/lowering/arrays/storage.co>`_ and `growable buffer
layout <../storage/Aggregates.rst#growable-array-buffers>`_.

For rectangular arrays with an open dimension and non-nullable rows,
the runtime copies and releases each row descriptor recursively. When a
fully fixed array crosses into growable storage, lowering copies its inline
cells into the row buffers. A nested write captures each checked index
in source order. After the right-hand side runs, it resolves those
coordinates against the current buffers before storing. The `rectangular
growable array test <../../../Compiler/Tests/Frontend/Driver/growable-rectangular-array.test>`_
checks copy independence, shape and bounds errors, and allocation balance.

An embedded row can reserve capacity while keeping its shape.
`reserveRow <../../../Compiler/Backend/src/lowering/arrays/rectangular.co>`_
evaluates the capacity first, then uses the saved indices to locate the
row in the current buffer. For ``rows[i]?.reserve(capacity)``, an absent
row skips the capacity expression. The `guarded array mutation test
<../../../Compiler/Tests/Frontend/Driver/guarded-array-mutations.test>`_
counts both index and capacity evaluations.

Indexing, removal and iteration use the element type selected during
checking. A nullable cell carries its presence byte through these operations.
An indexed read extracts the payload when the frontend has proved presence.
The `array bindings <../../../Compiler/Backend/src/llvm/arrays.co>`_ use
the allocation size and alignment of the LLVM storage type for buffer
operations. See the `nullable cell tests
<../../../Compiler/Tests/Frontend/Driver/growable-nullable-cells.test>`_.

An indexed read captures a mutable array before an index expression can
replace it. An indexed write saves its coordinate and checks bounds
before the right-hand side. A compound update also saves the old cell
value. The store uses the current descriptor and length because either
can change while evaluating the right-hand side.

Lowering tracks local owners and temporary snapshots in
zero-initialized entry-block slots. Temporaries are released after the
statement consumes them. Exiting a block releases its locals, including
when a ``break``, ``continue``, or ``return`` crosses that block.
The `lifetime test <../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-lifetime.co>`_
checks the live allocation count at scope boundaries. See `lifetime lowering
<../../../Compiler/Backend/src/lowering/ownership/buffers.co>`_ and the `linked driver test
<../../../Compiler/Tests/Frontend/Driver/growable-array.test>`_.

Class reference storage
-----------------------

LLVM represents each class or interface reference as an ``i64`` handle on
both targets. An array copy therefore retains each instance's identity
while its destination gets independent cells. The `handle lookup
<../../../Compiler/Backend/src/lowering/objects/value.co>`_ returns zero
for an absent reference. The `object comparison pass
<../../../Compiler/Backend/src/lowering/objects/equality.co>`_ compares
handles for ``===`` without accessing either instance. Array equality
consults the checked element operator selection.

Construction evaluates the checked arguments and defaults, allocates one
instance, and passes its handle as a hidden parameter through constructor
delegation. The concrete base occupies the prefix of the instance's
storage. The `class constructor
<../../../Compiler/Backend/src/lowering/objects/construction.co>`_ calls
the parent constructor first and initializes the remaining fields in
declaration order. Once the fields are ready, it evaluates the initial
state's payload and runs its entry hook, if present.
Lowering checks the combined field sizes and
alignment padding against the target's addressable size before emitting
the allocation. Fixed array backing storage inside a stored
aggregate belongs to the instance. Growable fields own their buffers.
See `class layout and callbacks <../../../Compiler/Backend/src/class_objects.co>`_.

The `ownership stack <../../../Compiler/Backend/src/lowering/ownership/scope.co>`_
records both class owners and buffers.
An entry-block slot holds the generation-checked handle separately from
the binding's value. Zero means that this slot has nothing to destroy.
The registry records the address of the current owner slot as an identity
and never reads through that address. Destruction retires the handle.
The registry increments the slot generation on retirement. A cleanup
slot holding the old handle cannot affect the next occupant.

For ``std::move(local)`` on a class instance, ``clothRtObjectMove`` checks
the live handle against the local's cleanup slot and the registry's
binding. It clears that slot and transfers the handle to a temporary slot
in one registry operation. Constructors, stores, returns and statement
cleanup then follow their usual paths. The `class move tests
<../../../Compiler/Tests/Frontend/Driver/class-moves.test>`_ cover both
local moves and moves of results returned by a later declaration.

For a constructed or moved instance, the caller keeps its temporary
through argument and default evaluation. Just before dispatch,
``clothRtObjectPass`` clears the temporary and records the parameter
index on the live object. ``clothRtObjectParameter`` claims the instance
for that parameter's cleanup slot. The index keeps an earlier alias of
the same handle from taking ownership. A call or conditional that produced
an alias or null leaves its cleanup slot empty, so the handoff skips it.
This handoff uses the existing handle ABI and requires no allocation.
The `ownership checker <../../../Compiler/Frontend/src/semantic/ownership/ownership.co>`_
records which class parameters are consumed. It checks direct calls
once all the bodies have been checked, including specializations.
See the `parameter move tests
<../../../Compiler/Tests/Frontend/Driver/parameter-moves.test>`_ and the
`temporary argument tests
<../../../Compiler/Tests/Frontend/Driver/temporary-parameters.test>`_.

For a field or element, the `member move
<../../../Compiler/Backend/src/lowering/objects/moves.co>`_ captures the
destination as it would for assignment. After evaluating a replacement
it resolves the saved indices against the current buffers.
``clothRtObjectMoveMember`` checks the owning address and transfers the
old instance to a temporary. Any replacement inherits the original parent
after a cycle check. Lowering writes the new value or clears the nullable
tag, then checks the container's invariants. See the `member move tests
<../../../Compiler/Tests/Frontend/Driver/member-moves.test>`_.

At the end of a statement, lowering walks the temporary entries in
reverse order. The runtime destroys an instance only if its binding
still matches the cleanup slot. A reference to a mutable class local
carries its cleanup slot so a fresh value can transfer to the caller.
See the
`temporary lifetime tests <../../../Compiler/Tests/Frontend/Driver/class-temporaries.test>`_.

Each direct class or interface field, including a nullable field, stores
its usual value at offset zero followed by a 64-bit cleanup slot. Both
live in the parent's allocation. The registry tracks which instances are
still temporary so a field can take ownership of a fresh constructor
argument without taking ownership of a named argument. On acquisition
the registry records the parent handle and the field's cleanup slot.
Cycle checks follow parent handles through fields, aggregate members,
state payloads and owning lists. A visitor creates no parent link.

Lowering writes the new value first. The `field ownership update
<../../../Compiler/Backend/src/lowering/objects/fields.co>`_ registers
any new child before the old child's destructor runs. A reference or
pointer to a direct object field carries a distinct access mode so an
indirect store can find the cleanup slot.
Array elements and struct fields use the value address itself as the
binding. See the `field ownership tests
<../../../Compiler/Tests/Frontend/Driver/class-fields.test>`_.

`OwnershipHelpers <../../../Compiler/Backend/src/program/ownership.co>`_
lets functions in the same module reuse buffer copy and disposal
functions and aggregate visitors. The `aggregate ownership pass
<../../../Compiler/Backend/src/lowering/ownership/aggregates.co>`_ emits
a function per aggregate layout to visit its class and interface handles.
It skips absent nullable payloads and follows the live cells of each
array descriptor. Only the address registered for a handle can release
it. Copying a struct or array therefore copies the handle without giving
the destination a second owner. When the array runtime moves a range of
cells, the registry updates matching addresses in the opposite direction
to the shift. A duplicate alias cannot move the same owner twice.

When a move changes the addresses of owning cells, ``ClothPass`` records
each owned handle's position in the source walk. ``ClothClaim`` binds it to the
corresponding address in the destination. These walks agree even when
one side stores a fixed array inline and the other uses a descriptor.
``ClothLocate`` counts handles across nested literal inputs, skipping
absent nullable payloads. An alias before its owner therefore stays an
alias when the literal becomes part of a larger value.

Moving a growable array to a fresh local can skip both walks. Transferring
the descriptor leaves the cells at their registered addresses. If a saved
address needs the original storage, lowering copies the buffers and binds
the owners to the new cells. Assigning a moved value or a complete
function result can reuse its buffers. The destination still collects
its previous owners. For a move into a class field,
``ClothReceive`` restores the owning positions and ``ClothInstall`` checks
the new parent for cycles before displaced children run their destructors.
See the `move assignment tests
<../../../Compiler/Tests/Frontend/Driver/move-assignments.test>`_.

An exact aggregate move into an internal function or a statically
selected class or struct method can select a ``.slots`` entry point.
Its aggregate parameters receive pointers to stack slots. Other
parameters keep their usual representation. The caller can clean up
each slot until dispatch. The callee releases or forwards the buffers
and clears their slots before returning. Virtual calls, function values
and exported calls use the ordinary value ABI and match each transferred
handle by parameter index and position. Constructors expose the matching
parameter's owners as each field is installed. See the `move tests
<../../../Compiler/Tests/Frontend/Driver/aggregate-moves.test>`_ and the
`buffer lifetime checks
<../../../Compiler/Tests/Frontend/Driver/value-ownership.test>`_.

The `standard collections
<../../../Compiler/Stdlib/StandardLibrary/src/std/collections.co>`_ use
the private ``collections.forward`` intrinsic to consume a value parameter
without requiring an owner from every caller. For a class, lowering
transfers only the parameter's matching cleanup slot to the temporary.
An empty slot leaves the result borrowed. Arrays and structs use the
aggregate move path. The list's index setter stages the replacement
until the second index check succeeds, then passes it to the setter
using the same parameter index as a method call. See the
`collection ownership tests
<../../../Compiler/Tests/Frontend/Driver/collection-owners.test>`_.

``OwningList.append`` saves a visitor and uses ``std::move`` on its value
parameter. This checks the exact cleanup slot before the `acquire
intrinsic <../../../Compiler/Backend/src/lowering/intrinsics/collections.co>`_
calls ``clothRtObjectAcquire`` to attach the instance to the list.
The array stores only the visitor.
``clothRtObjectRelease`` puts ownership in transit for the return from
``removeAt``. During ``clear``, the list detaches its array before invoking
destructors and rejects reentrant mutation. See the `owning list tests
<../../../Compiler/Tests/Frontend/Driver/owning-list.test>`_.

Before a replacement, the runtime links the displaced owners by registry
index using a stack slot for the head. After the write it binds fresh
instances and reclaims any previous owners present in the new value.
Only then does it destroy the remaining children, outside the registry
lock. A transfer by a destructor unlinks the affected child. See the `aggregate ownership tests
<../../../Compiler/Tests/Frontend/Driver/aggregate-owners.test>`_.

On a return edge, lowering moves matching owners into result slots before
cleaning up the remaining locals. It offers those instances to the caller
only after destructor calls finish. A destructor can therefore call a
helper that returns an alias without taking ownership of the result.
When aggregates participate, the compiler first visits eligible owner
slots in the scopes being exited. It protects matching handles in the
result until cleanup finishes, including handles reached through aliases.
For multiple results, ``ClothReserve`` records which result produced an
owner. ``ClothSelect`` makes it available when that destination is ready.
This keeps ``return items, std::move(items);`` from handing ownership to
the first copy. A discarded owner stays on the temporary cleanup stack.
Conditional arms transfer only owners created inside the arm. A borrowed
result carries the same handle and leaves its owner unchanged. See the
`class scope tests <../../../Compiler/Tests/Frontend/Driver/class-owners.test>`_.

The runtime validates the slot and generation before exposing its data.
For a direct method call, the backend captures the receiver and applies
the required checks before evaluating arguments and when accessing
the receiver. A field write retains its receiver through evaluation of
the source expression. Cleanup marks the instance as being destroyed,
invokes the concrete destructor chain, then cleans up owned fields in
reverse declaration order from the derived class through its bases.
The runtime retires the handle and releases native field storage.
Direct destructor access to ``self`` is permitted during the chain.
An immediate read of a fixed matrix with local indices
checks the owner when it selects the field. During an indexed write,
a subscript can destroy the owner, so lowering rechecks it before selecting
the next cell. See the `runtime ABI <../../../Compiler/Runtime/include/cloth/object.h>`_,
the `linked lifetime tests <../../../Compiler/Tests/Frontend/Driver/class-lifetime.test>`_,
and the `matrix owner check test <../../../Compiler/Tests/Frontend/Driver/fixed-array-owner-checks.co>`_.

Method and state dispatch
-------------------------

The checked call records a static receiver, a contract, any concrete
method type arguments, and any state qualifier. `MethodDispatch
<../../../Compiler/Backend/src/program/dispatch.co>`_ assigns that
combination a slot. The `class table
<../../../Compiler/Backend/src/program/classes.co>`_ stores each
concrete layout and its method and state rows. A base class can need
a layout before any body allocates an instance of it.

Whenever the body queue empties, lowering resolves new class and slot
pairs against the frontend's dispatch tables. It visits concrete classes
in order of first allocation and each class's states in name order.
Selected implementations enter the queue in that order and can introduce
more classes or slots. Once dispatch adds no more bodies, lowering emits
the constant tables in the same order. The call evaluates arguments and
defaults using its static contract before looking up the implementation
on the captured handle.

Each object records its concrete descriptor and an activation for each
active state. A state row contains the callable slots provided by that
state. The runtime scans active rows for a unique implementation. A
qualified slot has entries only for its named state. A separate state
definition attached to two hosts can require two bodies, each using its
host's checked attachment facts. Re-entry replaces one state's payload,
leaving releases it, and destroying the object releases every remaining
payload. A running method holds a snapshot of the payload it received.
See the
`object runtime <../../../Compiler/Runtime/src/object.c>`_.

Reference comparisons through a base class or interface use the checked
equality candidates for the concrete receiver and test the peer's nominal
type before calling a body. The frontend orders candidates with the same
specificity rule it uses for a direct operator and records competing peer
types. A match against a competing type reports an ambiguous overload.
Structural array comparisons use the selected
element operator, preserve operand order, and stop on the first mismatch.
For a checked indexed write, lowering captures the receiver and index once
and invokes the selected validator before the read and before the store.
A dedicated update on a class element needs only the captured handle after
the getter. See the `linked operator tests <../../../Compiler/Tests/Frontend/Driver/operator-dispatch.test>`_.

Direct calls and results
------------------------

The `declaration code <../../../Compiler/Backend/src/program/declarations.co>`_
looks up a checked body before building its LLVM signature. The lookup
also accounts for primitive receivers, default parameter indices and
calls that pass aggregates by slot. The `function table
<../../../Compiler/Backend/src/program/functions.co>`_ records the
declaration before queuing a local body. Calls into other native libraries
need only a declaration. A cursor advances through the queue so later
bodies can still find earlier primitive methods and enum initializers.

Each closed callable uses its ``GenericInstance`` signature and body facts
for names, expressions, control flow, and nested calls. The enclosing
type instance supplies field types, base types, and primary constructor
initializer facts. Constructor guarantees store a separate checked
signature on the enclosing instance so their defaults can reference
the guarantee's own parameters. See the `frontend specialization records
<../../../Compiler/Frontend/src/semantic/checked/instances.co>`_.

For each `call <../../../Compiler/Backend/src/lowering/calls.co>`_,
the `call plan <../../../Compiler/Backend/src/lowering/calls/plan.co>`_
selects the calling convention and captures any function pointer.
Lowering evaluates the `receiver
<../../../Compiler/Backend/src/lowering/calls/receiver.co>`_ before the
`written arguments <../../../Compiler/Backend/src/lowering/calls/arguments.co>`_.
It evaluates those arguments in source order and stores their values in
the checked parameter slots.

The selected declaration owns the `defaults
<../../../Compiler/Backend/src/lowering/calls/defaults.co>`_. Lowering visits
omitted parameters in order. Each default is an internal function receiving
the preceding parameter values. Its body uses the declaring scope, and
recursive calls reuse the same LLVM declaration. See the
`function ABI implementation <../../../Compiler/Backend/src/function_abi.co>`_.

A direct struct method receives the physical address of its receiver,
an owner, and an access mode. In programs with type guards, it also
receives a pointer to the enclosing checks. A mutable place lends its
address for the call. A value expression supplies a temporary copy. For a growable array
cell, each indexed buffer contributes a caller-local record with its
generation and its parent owner. Validating the receiver checks these
generations and the enclosing object, including its destructor-access
permission. The checks also apply when a method forwards its receiver or
passes a field by reference. Defaults and directly selected operators use
the same receiver ABI. See the `linked specialization
and borrowed-receiver tests <../../../Compiler/Tests/Frontend/Driver/generic-specialization.test>`_.

Cloth pointers and reference parameters occupy one target word. Standalone
programs use raw addresses when their borrows need no runtime checks.
Otherwise the word points to a function-local record containing the slot
address. Programs that borrow object fields also carry the owner handle
and permission to access a field during destruction. Growable array
element borrows carry the buffer's integer address and borrow generation.
Each enclosing growable buffer has its own record in the borrow's owner
chain. The runtime retires a generation when a structural change
invalidates its cells. Checking the recorded pairs before access also
detects reuse of an allocation address. A fixed-size local array keeps
its cells in place.

A borrow site outside repeated control flow uses one record in the
function's entry block. For object fields and array elements in a loop,
`livePointers <../../../Compiler/Backend/src/lowering/storage/references.co>`_
collects the pointers held by local bindings and expressions still being
evaluated. The site reserves enough stack records for these pointers plus
one free record. It selects a record that no saved pointer names.
Each nested owner or invariant link uses the same selected index in its
own table. The record remains intact while an earlier call argument or
assignment destination is in use, even if a later expression redirects
the pointer binding. Stack usage is bounded by the borrow sites,
pointers in scope and nesting of expressions. Repeated iterations
use these same records.
See `borrow record construction <../../../Compiler/Backend/src/lowering/storage/borrows.co>`_,
the `single-record IR test <../../../Compiler/Tests/Frontend/Driver/fixed-array-borrow-record.co>`_,
and the `reference invalidation tests <../../../Compiler/Tests/Frontend/Driver/reference-invalidation.test>`_.

A native interface with borrowed parameters uses the full version 3
record. It includes pointers to a numeric binding's range and the
invariants of the enclosing values. Returning
or forwarding a caller's pointer passes the original record. Its storage
lives in the frame that captured the address. See the `storage borrow test
<../../../Compiler/Tests/Frontend/Driver/storage-references.test>`_.

Lowering pipelines
~~~~~~~~~~~~~~~~~~

In the `evaluation order example
<../../language/expressions/Pipelines.rst#evaluation-order>`_, the
first call to ``next`` supplies the second argument of ``pair``.
Inspect ``@cloth.order`` in the IR from the `pipeline driver test
<../../../Compiler/Tests/Frontend/Driver/pipeline.co>`_.

.. code-block:: sh

   cloth --kind executable --src Compiler/Tests/Frontend/Driver/pipeline.co \
       --emit llvm-ir -o build/pipeline.ll

The two calls to ``next`` produce separate SSA values. The call to
``pair`` uses them in reverse order. The pipeline needs no runtime
helper. In `pipeline lowering
<../../../Compiler/Backend/src/lowering/expressions/captures.co>`_, lower child 0
of the `checked pipeline <Frontend.rst#checking-pipelines>`_ once. Stop
if that expression transferred control. Save the enclosing
``FunctionLowering.pipelineInput``, install the captured value and lower
child 1. Each ``PipelineInput`` reads this value. Restore the enclosing
value before continuing. Match and comparison subjects have separate
storage so they can nest inside a stage.

When boxing a numeric input, ``numericBinding`` follows
``CheckedProgram.valueSource`` to find the original declaration's bounds.
The box takes its value from the capture. In ``x |> saved(change(x), _)``
the box carries the old value and its constraint even after ``change``
writes to ``x``. See the `pipeline context tests
<../../../Compiler/Tests/Frontend/Driver/pipeline-context.co>`_.

Mark the `ownership stack <../../../Compiler/Backend/src/lowering/ownership/scope.co>`_
before evaluating the input. When the last temporary added since that mark
owns the exact result, use its value directly. Its cleanup slot stays live
through the stage, including a skipped call or an early exit. The argument
still follows the usual parameter passing rules. The
`capture test <../../../Compiler/Tests/Frontend/Driver/pipeline-captures.co>`_
checks the generated copies for a string, a struct and a growable array.

For borrowed inputs, use `snapshot <../../../Compiler/Backend/src/lowering/arrays/storage.co>`_
before the receiver or other arguments can change a buffer. For example,
in ``meter.samples |> first(meter.replace(), _)`` the call reads the
original elements even though ``replace`` overwrites the first one.
``holdPointer`` keeps a borrowed pointer's descriptor available until
``releasePointers`` restores the previous mark. See the
`buffer and control flow tests <../../../Compiler/Tests/Frontend/Driver/pipeline-flow.co>`_.

When a pipeline initializes a class binding, ``valueSource`` identifies
the final stage. If it produced the only temporary owner, the binding
can keep that slot directly.

For an owned class argument, ``temporaryObjectOwner`` finds the
producer's cleanup slot through ``ownerSource``. The `dispatch code
<../../../Compiler/Backend/src/lowering/calls/dispatch.co>`_ calls
`passArguments <../../../Compiler/Backend/src/lowering/ownership/arguments.co>`_
to transfer ownership. If a guarded receiver is absent or an argument jumps
out of the call, the caller still cleans up that slot. The
`ownership test <../../../Compiler/Tests/Frontend/Driver/pipeline-ownership.co>`_
checks the order and number of destructor calls on these paths.

Thread confinement
------------------

The current generated ownership and borrow checks assume one designated
thread executes Cloth code. The object registry lock protects slot
metadata; ``clothRtObjectData`` releases it before the generated load or
store. The array-borrow lock likewise protects generations only while
checking them. Another thread could retire storage between either check
and its use, or race with a field or element write. A ``final`` binding
does not make nested storage immutable. Neither lock turns a visitor into
permission for concurrent access.

Supporting shared Cloth storage will require a guard held from validation
through the complete read or write, synchronization of every mutation,
and reclamation that waits for active guards before freeing memory. Array
growth and destruction must invalidate future visits while preserving
storage used by an in-flight guard. The `current thread rule
<../../language/objects/Ownership.rst#thread-boundaries>`_ keeps those
operations outside the supported surface until those mechanisms exist.

Lifetime and bounds check elision
---------------------------------

Lowering can extract a constant fixed-array cell directly only after
emitting its bounds guard. A dynamic array index is compared at its full
signed or unsigned width before conversion to a pointer-sized offset.
When a later argument or right-hand side can change a growable buffer,
the saved coordinate is checked again against its current length. Array
element GEPs do not carry LLVM's ``inbounds`` promise.
Array traversal snapshots a mutable source before the body can clear it;
fixed-shape equality uses its known cell count only for inline storage.

A class receiver check can be omitted for a frontend-proven live handle
until an effect that may destroy it. Calls recheck that receiver after
effectful arguments. Direct ``self`` access during its destructor uses the
still-registered identity. A borrowed address skips its owner check only when
it has no owner or a constant zero owner; any array generation it carries
is still checked. An immutable independent local can avoid a buffer
snapshot because it cannot be rebound during index evaluation. The
`optimization guard test
<../../../Compiler/Tests/Frontend/Driver/optimization-guards.test>`_
compares exact results and runtime diagnostics from the same generated IR
compiled at LLVM O0 and O3.

For byte-sized C parameters and results, the `runtime bindings
<../../../Compiler/Backend/src/llvm/runtime.co>`_ add LLVM ``zeroext``
attributes to both the declaration and the call where the target C ABI
requires them. An optimized C runtime can read the full argument register
and rely on those upper bits being zero. The `sanitizer test
<../../../Compiler/Tests/Frontend/Driver/sanitizer-model.test>`_
checks these attributes in generated IR and runs with ASan and UBSan.

Zero results use LLVM ``void``, one uses its value type, and several use
an LLVM struct in declaration order. A grouped write captures the source
values before changing any destination. Growable results transfer
independent buffers to the caller, which registers each for cleanup.
For a deferred read, lowering uses the checked block and result index.
Each return in that block branches to the read's continuation after
preserving the results and releasing block-local owners. The enclosing
function's locals remain available on the next read. See the
`linked call and result tests <../../../Compiler/Tests/Frontend/Driver/call-results.test>`_.

The external C ``main`` adapts host arguments and exit status when the
Cloth signature requires it. Calls from Cloth use the original
signature. The runtime keeps argument bytes alive until the entry
returns, including after a Cloth array copy or resize. See the
`argument runtime <../../../Compiler/Runtime/src/arguments.c>`_ and
`process status cases <../../../Compiler/Tests/Frontend/Driver/entry-arguments.test>`_.

Control flow and effects
------------------------

Use the selected call and parameter bindings when lowering a call.
Evaluate explicit arguments in written order. When an operand transfers
control, preserve earlier effects and skip later operands and the operation
itself. For example, a ``return`` inside a call argument can finish the
caller before the callee is entered. At a branch join, give an LLVM phi
node an incoming value only from a block that actually reaches the join.
See `expression dispatch <../../../Compiler/Backend/src/lowering/expressions.co>`_
and `control-flow lowering <../../../Compiler/Backend/src/lowering/control_flow.co>`_.

For a `cast or type check
<../../../Compiler/Backend/src/lowering/expressions/unary.co>`_, a selected
operator takes precedence over a state operation. A `provider
<../../../Compiler/Backend/src/lowering/expressions/names.co>`_ such as
``::type`` evaluates a value receiver for its effects even when the result
depends only on the receiver's type. The `metadata tests
<../../../Compiler/Tests/Frontend/Driver/type-metadata-constants.co>`_ count
calls to ``sample`` in ``sample(calls)::type::extent``.

For `built-in scalar operations
<../../../Compiler/Backend/src/lowering/expressions/binary.co>`_, arithmetic
converts the left operand before evaluating the right. Comparisons evaluate
both operands before converting either one.

For a match, save the subject once before entering the conditional
branches. For a named subject, use the same immutable binding for
explicit reads and implicit comparisons. A direct jump uses the
enclosing return or loop target. Only arms that reach the join supply
results. A payload test branches on the presence flag before evaluating
its right operand. The absent edge can still reach later arms even
if the operand returns from the function. Restore the outer subject
after lowering a nested match. Exhaustiveness lets the final failed
test end in ``unreachable`` when there is no fallback. See the
`match result tests <../../../Compiler/Tests/Frontend/Driver/match-results.co>`_
and `named match tests <../../../Compiler/Tests/Frontend/Driver/named-matches.co>`_.

Lower ``LoopGuard`` as a conditional statement inside ``loopBody``, after
installing the loop's jump targets. A failed test skips the body and
reaches the same cleanup and continuation as ``continue``. This keeps
the range step, snapshot advance, or ``while`` test reachable even when
every path through the body jumps. The `loop guard tests
<../../../Compiler/Tests/Frontend/Driver/loop-guards.co>`_ include a
rejected iteration whose step triggers the range progress check.

For ``JumpGuard``, the true branch lowers the original jump, including
return value evaluation and any cleanup needed to leave the scope. The
false branch continues in the current scope. The `jump guard tests
<../../../Compiler/Tests/Frontend/Driver/jump-guards.co>`_ check evaluation
order for multiple results and ownership when a guarded move is skipped.

Lower ``StateGuard`` as a conditional statement. Keep the receiver,
payload or arguments, and transition or dispatch in the true branch.
The false branch reaches the next statement without entering the state
runtime. The `state guard tests <../../../Compiler/Tests/Frontend/Driver/state-guards.co>`_
trace receiver and argument evaluation, entry hooks and dispatch.

For ``AssignmentGuard``, branch on the condition before computing a
destination. On the true branch, the `assignment dispatcher
<../../../Compiler/Backend/src/lowering/assignments.co>`_ lowers the original
assignment or update. The false branch skips index validation, value
evaluation and binding checks. The `assignment guard tests
<../../../Compiler/Tests/Frontend/Driver/assignment-guards.co>`_ trace
an overloaded indexed update and both values of a swap.

For a `grouped update <../../../Compiler/Backend/src/lowering/updates/grouped.co>`_,
capture each destination before loading the original values. Preserve
array coordinates and borrow descriptors across operand evaluation.
Lower a shared producer once and select each result before computing
replacements. During writeback, refresh growable array addresses and
validate overloaded indices again. Check the enclosing invariants after
each uninterrupted sequence of direct stores and before invoking a
setter or mutating operator. The `grouped destination tests
<../../../Compiler/Tests/Frontend/Driver/grouped-destinations.co>`_ cover
index effects, a replaced array buffer and two fields of a guarded struct.

For a dedicated struct operator on an array cell, the captured
coordinates identify the receiver. As ``refresh`` walks the current
buffers, ``ReceiverBorrow`` links each generation to its parent.
Pass the resulting borrow to the operator so its body still detects
invalidation. An explicit reference keeps its original generation.
See `struct receivers <../../../Compiler/Backend/src/lowering/structs/receiver.co>`_
and `rectangular rows <../../../Compiler/Backend/src/lowering/arrays/rectangular.co>`_.

For `conditional updates
<../../../Compiler/Backend/src/lowering/updates/conditional.co>`_, save the
truth or presence test for every destination before lowering any operand.
Branch on the union of the tests for a shared producer. Branch separately
for each pairwise operand, conversion and store. A skipped setter keeps
the pending invariant checks for surrounding direct writes. The
`ownership tests <../../../Compiler/Tests/Frontend/Driver/conditional-ownership.co>`_
exercise unused class results and independent array snapshots.

When several results contain class handles and at least one is an
aggregate, `resultOwners <../../../Compiler/Backend/src/lowering/ownership/results.co>`_
reserves the temporary owners by result position.
On the edge that performs a store, select only that position's owners.
Cleanup releases any unselected results. The `grouped ownership test
<../../../Compiler/Tests/Frontend/Driver/grouped-ownership.co>`_ checks
destructor order for an unused result and an early return.

For plain multiple assignment, `receive
<../../../Compiler/Backend/src/lowering/assignments/distribution.co>`_ evaluates the
producer once. It uses `selectResult
<../../../Compiler/Backend/src/lowering/results.co>`_ to extract each
value and saves them all before the first write. During writeback it
selects one destination at a time, including the receiver and key of a
custom index setter. This lets later indices observe earlier stores.

When one floating-point literal supplies several destinations of different
precision, `distributedValue <../../../Compiler/Backend/src/lowering/results.co>`_
uses `floatLiteral <../../../Compiler/Backend/src/lowering/expressions/literals.co>`_
to round the original text directly at each precision. In the `grouped
declaration test <../../../Compiler/Tests/Frontend/Driver/declaration-groups.co>`_,
``1.00000001`` rounds to ``1.0`` for ``float<16>`` and stays above ``1.0`` for
``float<64>``.

For ``CallableGuard`` and ``TypeGuard``, `checkContract
<../../../Compiler/Backend/src/lowering/contracts/contracts.co>`_ lowers each child
in order. A successful check leads to the next test. The failure branch
reports that child's source span and, for a list, its position and the
total count. See the `guard list tests
<../../../Compiler/Tests/Frontend/Driver/guard-lists.co>`_.

The selected function or method checks its preconditions after binding
the parameters. An inherited list uses the original declaration's names
with the implementation's receiver and parameter storage. The final
success branch enters the body. A failure reports ``C5001`` and exits
with status 1.

After evaluating arguments and defaults, the caller records its location
in a thread-local slot. A guarded callee takes that location before
evaluating its first condition and keeps it for the whole list. Nested
calls get their own locations. An
indirect caller clears the slot on return in case the selected function
had no guard. This keeps the calling convention unchanged. See the
`entry checks <../../../Compiler/Tests/Frontend/Driver/callable-guards.co>`_
and `separate library test <../../../Compiler/Tests/Frontend/Driver/callable-guard-library.test>`_.

Lower a ``TypeGuard`` to a check that accepts a struct address or class
handle and a source location. A completed literal supplies the struct
snapshot. The outermost ``::new`` installs the concrete class check on
the object, preserving derived guards through base handles. It calls
the nearest guarded base first. The runtime defers the host's check
until a state transition and its entry hook finish, and suppresses it
during destruction.

Field projections retain the enclosing storage. Struct method receivers
and borrow records carry the outer checks through calls. After a write
the runtime walks from the innermost affected value outwards. Grouped
assignments submit all affected owners after the last store so the
runtime can check each once. See `invariant lowering
<../../../Compiler/Backend/src/lowering/contracts/invariants.co>`_, the `owner records
<../../../Compiler/Runtime/include/cloth/object.h>`_ and the `native tests
<../../../Compiler/Tests/Frontend/Driver/type-guards.co>`_.

A failed invariant reports ``C5002``. For both guard failures,
`source lowering <../../../Compiler/Backend/src/lowering/intrinsics/system_exit.co>`_
embeds the path, original lines, first line number and byte offsets of
each label in a constant ``ClothDiagnosticSite``. The `runtime reporter
<../../../Compiler/Runtime/src/process_diagnostic.c>`_ highlights the
operation first and the declaration second. The two excerpts can come
from different modules. A shared line needs only one source panel.
The runtime never opens the source files.

Guarded access evaluates the receiver once. When the checked
type is nullable, its presence byte branches around the continuation.
On the present edge, the continuation refers to the captured
payload, so a nested field read uses the ordinary checked struct layout.
A frontend presence proof supplies that payload directly. A plain field
result becomes present, and an already nullable field keeps its own tag.
The absent edge supplies a null result to the join. The `guarded field
test <../../../Compiler/Tests/Frontend/Driver/guarded-struct-field.test>`_ covers
nested guards, fallback side effects, and a receiver that returns early.

For a built-in range constructor, lower both endpoints in
source order at the checked numeric width. Floating-point construction
checks both endpoints for infinity and NaN before producing the range.
The `standard range struct <../../../Compiler/Stdlib/StandardLibrary/src/std/range.co>`_
supplies the storage layout. Its fields hold the start, the end, and a
one-byte inclusion flag in that order. An immutable local holds this
aggregate in SSA. A value-producing ``if`` selects the whole
aggregate so the endpoints and flag come from the same arm. See the
`range representation <../../../Compiler/Backend/src/lowering/ranges/value.co>`_ and
`checked storage layout <../../../Compiler/Backend/src/module/types.co>`_.

Locals and struct fields use the same range type from
`range lowering <../../../Compiler/Backend/src/lowering/ranges/value.co>`_. For ``Range<T>?``, the standard nullable layout puts a
presence byte before the aligned range payload. Comparisons with ``null``
read that byte. The inclusion flag stays inside the payload, so even
the all-zero payload of ``0..0`` can be present. When the frontend
proves a local or field present, ``readValue`` projects that payload for
membership or iteration. The `nullable range driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-integer-range.test>`_ covers fallback
evaluation. The `struct range field test
<../../../Compiler/Tests/Frontend/Driver/struct-range-fields.test>`_ checks that clearing
a field preserves the range in a previously copied struct.

For a built-in membership test, lower the operands in source order,
including when equality places the range first. Compare the member with
the start and end using the checked integer signedness or ordered
floating-point comparisons. The inclusion flag selects the upper-bound
test. ``!=`` negates the membership predicate before it becomes a Cloth
boolean. The `integer membership test
<../../../Compiler/Tests/Frontend/Driver/integer-range-membership.test>`_ and
`floating-point membership test
<../../../Compiler/Tests/Frontend/Driver/float-range-membership.test>`_ cover
endpoint effects, early returns, and both operand orders.

The frontend keeps the nullable range type when checking a conditional
operand, so a literal range and a ``null`` branch share the peer's type.
For structural equality, evaluate the left range before
the right. ``equalRanges`` compares each pair of
integer endpoints at its checked width and the inclusion flags as LLVM
predicates. For a comparison with a nullable operand, lift a plain range
to a present value. Nullable equality selects the structural result
when both operands are present and compares presence otherwise. This
keeps an unused payload out of the result. Negate the resulting predicate
for ``!=``, then convert it to a Cloth boolean. The `range equality
driver test <../../../Compiler/Tests/Frontend/Driver/integer-range-equality.test>`_
and the `nullable range equality driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-integer-range-equality.test>`_
check presence, individual field differences, operand effects, and early
returns.

For built-in array equality, the frontend checks rank and cell type.
`arrayComparison <../../../Compiler/Backend/src/lowering/arrays/equality.co>`_
evaluates both operands once in source order.
When a computed right operand can reassign a mutable left local, lowering
captures the left presence and any cells the comparison needs.

For a growable operand, lowering reads the
descriptor's logical length. A fixed-size peer supplies its declared
length. ``compareBuffers`` enters the cell loop only for two present
arrays with equal, nonzero lengths. It loads each cell at its checked
type. Scalar comparison uses the full integer width, the boolean truth
value, the Unicode scalar value, or ordered floating-point equality.
Even a comparison of a buffer with itself visits the cells because a
NaN compares unequal to itself. The `growable scalar tests
<../../../Compiler/Tests/Frontend/Driver/growable-scalar-arrays.test>`_ exercise
signed zero and NaN at 16, 32 and 64 bits.
The `linked traversal tests
<../../../Compiler/Tests/Frontend/Driver/growable-array-traversal.test>`_
exercise mixed storage, empty buffers, and operand evaluation order.

For different shapes, equality holds only when both arrays are absent.
For matching empty shapes, the presence flags determine equality. Both
cases skip the cell loop. For matching nonempty shapes, a branch admits
only two present arrays to the loop. Its other edge returns the equality
of the flags, so an absent payload cannot affect control flow. The
`nullable comparison test
<../../../Compiler/Tests/Frontend/Driver/nullable-fixed-array-equality.test>`_
exercises these paths and operand side effects.

Contiguous rows that are always present share a flat cell buffer.
Dividing its allocation size by the cell's stride gives the cell count, including
for padded integer types. A single target-sized index visits the cells in
row order and stops at the first unequal pair. The loop uses scalar
equality or range equality, preserving the cell type's
rules for NaN, null, and range end inclusion. See the `rectangular
comparison test <../../../Compiler/Tests/Frontend/Driver/rectangular-array-equality.test>`_
and the `range array test <../../../Compiler/Tests/Frontend/Driver/fixed-array-range-equality.test>`_.

Array equality walks contiguous dimensions in one
loop up to the next nullable row. Two absent rows compare equal.
A difference in presence ends the comparison. When both rows are
present, it recurses into their elements. An empty row still
has a presence tag to compare. The `nullable row driver test
<../../../Compiler/Tests/Frontend/Driver/nullable-array-rows.test>`_ covers nested
row tags, equality after clearing or replacing a row, and a right
operand that reassigns the left array.

`rangeLoop <../../../Compiler/Backend/src/lowering/ranges/iteration.co>`_ uses the
checked counter type. A range written in the header supplies its
bounds directly. For a stored range, the loop extracts the bounds once
on entry. Both paths feed the same counter phi. The end test uses the
inclusion flag, with signed or unsigned comparisons for integers and
ordered comparisons for floats. The
`stored range test <../../../Compiler/Tests/Frontend/Driver/stored-integer-range-loop.test>`_
exercises repeated traversal and conditional bounds.

A range loop's ``continue`` goes to its step. For ``n = expression``, save
the counter the body left behind before evaluating the expression, which
can itself write to ``n``. The no-progress guard fires if the replacement
equals that saved value and would start another iteration. Use the block
after the guards as the predecessor for the phi node's next value. A step
that returns from the function contributes no back edge. The
`assignment driver test <../../../Compiler/Tests/Frontend/Driver/assignment-integer-range-loop.test>`_
exercises the side effects, and the `lowering tests
<../../../Compiler/Tests/Frontend/Driver/additive-integer-range-loop.test>`_ exercise positive and negative steps.

Floating-point loops compare the rounded next counter with the saved
counter for every step, including the default increment. The `range checks
<../../../Compiler/Backend/src/llvm/scalar/guards.co>`_ reject non-finite
endpoints and steps. On 32-bit x86, the `x87 helpers
<../../../Compiler/Backend/src/llvm/scalar/x87.h>`_ store and reload the
result at the computation width so the next operation sees the rounded
value. Half arithmetic uses a single-precision intermediate before
`conversion to half <../../../Compiler/Backend/src/llvm/scalar/half.h>`_.
If an x87 sum, difference, product, or quotient lands halfway between
two binary64 values, lowering rechecks the operation toward the other neighbor and
restores the caller's rounding mode before narrowing. This distinguishes
an exact tie from a value that first rounded to the midpoint in x87.
See the `arithmetic rounding test
<../../../Compiler/Tests/Frontend/Driver/float-arithmetic-rounding.co>`_. The loop
also rounds its bounds and step amount before comparing them. The
`floating-point loop test <../../../Compiler/Tests/Frontend/Driver/float-range-loop.co>`_
covers the three native floating-point widths.

For an array, `iteration lowering
<../../../Compiler/Backend/src/lowering/arrays/iteration.co>`_ captures
the source before entering the body. A mutable source needs a
copy because the body can change a row that the loop has yet to visit.
The target-sized index advances along the outer dimension. With inline
rows, each load yields a whole row, even when the row contains zero cells.
For a growable source, the entry branch skips an empty buffer
and the back edge uses the captured length. A mutable source supplies
an owned snapshot for the lifetime of the loop. A read-only local can
lend its buffer directly.
Lowering copies the element into a writable slot allocated once in the
function's entry block. Each visit initializes the slot from the captured
array. ``continue`` advances the index and ``break`` exits the loop.
The `array iteration driver test
<../../../Compiler/Tests/Frontend/Driver/fixed-array-iteration.test>`_ checks row
mutation, empty dimensions, and nested traversal.

Standard library calls and stored values
----------------------------------------

For a collection loop, lowering calls the ``foreach`` operator selected
by the frontend once and projects the checked slots
and element fields. A returned snapshot owns its growable buffers through
the loop exit. Assigning a struct or fixed array containing those buffers
copies the buffers before releasing the destination. Class disposal,
temporary cleanup and return-value transfers use the same per-type
operations. See `buffer ownership <../../../Compiler/Backend/src/lowering/ownership/buffers.co>`_.

The checked operation selects the primitive implementation and its adapted
arguments. The checked body supplies formatters
for explicit conversions, printing, and interpolation. A type information
value points to a module constant with its spelling, element descriptor,
rank, extent, width and predicates. `ModuleGlobals
<../../../Compiler/Backend/src/program/globals.co>`_ shares these constants,
enum field tables and boxed number descriptors across bodies.
See `built-in lowering
<../../../Compiler/Backend/src/lowering/text/intrinsics.co>`_ and `type metadata
<../../../Compiler/Backend/src/lowering/type_metadata.co>`_.

The text runtime allocates immutable UTF-8 bytes with a reference-counted
owner. A copy or nonempty substring retains that owner. Replacing a
stored string or leaving its scope releases its reference. A call borrows
its arguments and transfers ownership of each string result to its caller.
Arrays and aggregate fields use the same copy and disposal operations.
The last release frees the allocation. The `streaming input test
<../../../Compiler/Tests/Frontend/Driver/string-lifetime.co>`_ keeps a substring
from the first line while discarding thousands of subsequent lines.

During a native Cloth call, ``charAt`` remembers the next scalar index and
byte offset for the most recently indexed string view on each thread.
The cursor retains the indexed view's owner. Reading consecutive indices in that view decodes each scalar once.
``substring`` can resume at that offset when locating its start, then scans
from there to its end. A backward lookup or a different view starts at
byte zero. The outermost Cloth call clears the cursor when it returns,
so a native caller can reuse borrowed storage. See the
`linked traversal test <../../../Compiler/Tests/Frontend/Driver/char-at-traversal.co>`_.

Trimming finds the scalar bounds of a view. Case conversion and replacement
use the same cursor to read the input sequentially on each pass.
See `Strings and arrays`_ for how the library builds the result.

The `file runtime <../../../Compiler/Runtime/src/files.c>`_ borrows a
reusable buffer for each native path lookup. It copies the UTF-8 bytes
on POSIX and converts them to UTF-16 on Windows. Overlapping lookups
and paths larger than the buffer use separate storage. The runtime
releases the name as soon as the native call returns.

Each file stream or directory search belongs to its owner's object
registry slot. A file's slot also stores its read or write mode. Lowering
maps runtime status codes to the checked enum cases by name, so the
library can reorder its cases.

``File.readString`` reads into unpublished string storage. The remaining
size of a regular file gives an initial capacity hint capped at 8 MiB.
The reader respects the byte limit and probes for more input before
growing, including on pipes. It checks UTF-8 before publishing the
string and discards partial storage on a read or decoding failure.
The library reports those two errors separately.

For ``Path.entries()``, a private ``DirectorySearch`` owns the handle.
If reading a name fails, the runtime discards the partial array and
scope cleanup closes the search. After a successful read the library
checks the close result before moving the names to the caller. The
close operation clears the slot even on failure, so cleanup never
retries a close. See the `resource lifetime test
<../../../Compiler/Tests/Frontend/Driver/runtime-paths.co>`_ and the
`linked consumers <../../../Compiler/Tests/Frontend/Driver/stdlib-native.test>`_.

Runtime calls and object output
-------------------------------

A numeric method receives the primitive value at its declared width. The
checked receiver determines the signedness of integer operations and the
floating-point format in the specialized body. Numeric library intrinsics
lower to bit counting, radix conversion, floating-point absolute value,
floating-point formatting, and runtime error reporting. Printing calls the
selected formatter inside the imported Cloth console function.
``println`` writes the newline separately so it can use the original
string. Its write intrinsic passes a string descriptor to
``cloth_rt_text_write_v2`` for standard
output or ``cloth_rt_text_write_error_v2`` for standard error. An integer division
with a variable divisor needs a failure path for zero. The runtime writes
the diagnostic and terminates the process. The `runtime dependencies
<../driver/Objects.rst#runtime-dependencies>`_ identify the C source a
caller needs when linking each operation.

For ``std::exit(code, reason)``, the caller evaluates both arguments in
source order. For either exit overload, lowering embeds the file name,
source line and byte span of the caller's ``exit`` token in the object file.
A constant zero status skips this step. For a nonzero 32-bit status,
the process runtime sends the excerpt to the same
`Diagnostics renderer <../../../Compiler/Diagnostics/src/cde/render.c>`_ used by the compiler.
The two-argument intrinsic passes the converted 32-bit status,
data pointer and target-sized byte length to ``cloth_rt_exit_message``.
A null reason supplies a zero-length span. The
`process runtime <../../../Compiler/Runtime/src/process.c>`_ writes exactly that
span, including embedded zeros. Both exit helpers are non-returning.
They bypass the cleanup instructions on normal return edges. Registry
shutdown releases storage without invoking user destructors.
The `linked exit tests <../../../Compiler/Tests/Frontend/Driver/process-exit.test>`_
check observable argument effects, output bytes and process status.

The `output module <../../../Compiler/Backend/src/module/output.co>`_
verifies the LLVM module before emission. For ``--emit llvm-ir`` the
`output bindings
<../../../Compiler/Backend/src/llvm/output.co>`_ print that module as text.
For object and assembly output they invoke the target machine. The
`driver <../../../Compiler/Frontend/src/driver.co>`_ checks that the requested
destination cannot overwrite an input source. The `writer
<../../../Compiler/Frontend/src/file/output_file.co>`_ borrows the bytes
from ``OutputBuffer``, which owns the LLVM result independently of the
module. The driver releases the lowering state and module before the
writer reserves a temporary filename in a native buffer.
On Windows a second buffer keeps the wide destination path alive
through the rename. The writer creates a new file in the destination
directory, retrying with another name if the file already exists.
It writes the bytes and closes the file before renaming it over the output.
A failed check or write preserves a previous output file.
The `driver test <../../../Compiler/Tests/Frontend/Driver/emit.test>`_
checks output names and assembles and runs the emitted code. The
`IR test <../../../Compiler/Tests/Frontend/Driver/emit-llvm-ir.test>`_ assembles both
target widths with ``llvm-as`` and checks their triples. The
`target tests <../../../Compiler/Tests/Frontend/Driver/emit-object-targets.test>`_
inspect the object format, and the `failure tests
<../../../Compiler/Tests/Frontend/Driver/emit-object-errors.test>`_ check diagnostics
and existing output files.
