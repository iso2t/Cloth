.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

The Cloth compiler
==================

Cloth builds its own compiler. From the repository root, follow the
`build guide <../Documentation/building/Building.rst>`_ to install the
toolchain. Run ``make`` to build ``build/cloth``, then inspect a source file.

.. code-block:: sh

   make
   build/cloth -L Compiler/Frontend/src/lexer/lexer.co
   build/cloth -P Compiler/Frontend/src/lexer/lexer.co
   build/cloth -S Compiler/Frontend/src/lexer/lexer.co
   build/cloth --src Compiler/Tests/Frontend/Driver/Inputs/println.co

The `project manifest <build.k>`_ defines the driver and four modules.
The `frontend <../Documentation/compiler/internals/Frontend.rst>`_ parses and
checks source files. The `backend <../Documentation/compiler/internals/Backend.rst>`_
lowers the checked program with the LLVM C API. Both use the
`diagnostics module <Diagnostics/README.rst>`_. All three use the
`Support module <Support/src/api.co>`_ for scoped native buffers.
The `standard library <Stdlib/README.rst>`_ ships as source alongside
the `C runtime <Runtime/src/>`_.

To use ``NativeBuffer`` in a compiler module, declare ``uses "Support"`` in
its manifest and import ``using Support: NativeBuffer;``. A call to
``reserve(count, width)`` returns the address of uninitialized storage or
zero for an empty request, overflow or allocation failure. Finish using
the bytes before the next reservation. Pass ``handle()`` to a native
helper that needs to grow the buffer. The handle is borrowed.
``NativeBuffer`` creates and releases the descriptor through bindings
private to Support. The `standalone buffer test
<Tests/Frontend/Driver/native-buffer.co>`_ shows how to build a consumer
and link it with Support.

The `driver <Frontend/src/main.co>`_ prints tokens for a bare path.
With ``--src PATH`` it checks the source and its imports by default.
An explicit inspection flag works with either form. Use ``--help`` to list
the options and ``--version`` to print the compiler version. An error writes
a diagnostic to standard error and returns one. The driver prints a table
or tree only once the requested stage succeeds.

The driver looks for ``lib/cloth/stdlib`` next to the executable and
recognizes the standard library in a source checkout. An explicit
``--stdlib PATH`` overrides that lookup. Use ``--source-module NAME=SOURCE``
to bind an import to source compiled with the entry file. To supply
source for a library declared with ``--extern OWNER=API``, use
``--source-module OWNER.NAME=SOURCE``.

Inspect declarations
--------------------

``-S`` (or ``--symbols``) collects declarations in the entry file. Each
level of indentation is a scope. For example, the start of the
``Lexer`` class shows its primary constructor and the first two fields
in initialization order.

.. code-block:: text

   public Type Lexer [18:26-18:31]
     public Constructor Lexer(SourceFile source) (primary) [18:26-18:31]
     private Field source: SourceFile (field 0) [18:43-18:49]
     private Field tokens: Token[] (field 1) [19:18-19:24]

The `symbol table <Frontend/src/semantic/symbol_table.co>`_ records
visibility, ownership and source locations. It keeps overloads together
and detects conflicting declarations. You can inspect a file with missing
dependencies because collection stops before resolving imports or checking
function bodies.

Check a program
---------------

``--check`` (or ``-C``) is silent on success. The
`import loader <Frontend/src/semantic/imports/resolution.co>`_ resolves project
modules from the entry file's directory. Pass ``--extern NAME=PATH`` for
each external module. The driver uses ``lib/cloth/stdlib`` next to the
compiler executable even when that directory has no ``std/prelude.co``.
If the directory is absent, development builds can find
``Compiler/Stdlib/StandardLibrary/src`` in the checkout. An explicit ``--stdlib DIR``
takes precedence over both.

Each file keeps its own
`namespace selections <../Documentation/language/source/Namespaces.rst>`_.
For example, ``using samples.Tools;`` lets the
`qualified import example <Tests/Frontend/Driver/Inputs/qualified-imports/main.co>`_
refer to ``Tools::Counter`` in a declaration, a constructor call and an
``is`` test. Inside ``read``, the parameter named ``Tools`` takes precedence
over the module, so ``Tools::reading()`` calls the instance's state method.
The example prints ``3`` and returns zero.

The `module directory index <Frontend/src/file/module_directory.co>`_
matches each path component by its normalized Unicode spelling and keeps
the original filename for opening the source. If two files match the
same normalized name, the compiler reports ``C3099``.

Before resolving types, the
`intrinsic checker <Frontend/src/semantic/declarations/intrinsic_bindings.co>`_
registers the primitive families and operations declared by the selected
standard library. It checks the module, namespace and owner of each
binding, including unused declarations. For example, the
`binding tests <Tests/Frontend/Semantic/intrinsic-bindings.test>`_
declare ``text.utf8.decode`` twice in ``std/strings.co``. The checker reports
``C3136`` and points to both declarations before checking their signatures.

The `signature pass <Frontend/src/semantic/signatures.co>`_ resolves
types and checks overloads before the
`body checker <Frontend/src/semantic/bodies.co>`_ checks initializers,
local bindings, expressions and control flow. The
`checked program <Frontend/src/semantic/checked_program.co>`_ retains
declaration signatures, expression results and the selected overload
and parameter mapping for each resolved call. It also records whether
a loop can exit and whether its body can reach the next iteration.

The `public signature checker <Frontend/src/semantic/declarations/public_surface.co>`_
checks the types exposed by a public declaration, including type arguments
and generic bounds. In the
`public block test <Tests/Frontend/Semantic/public-blocks.test>`_,
``fn<Hidden> leak()`` returns a private class. The checker reports
``C3117`` at the return type and marks both the class declaration and
the ``pub`` keyword that made the function public.

The `numeric inference examples <Tests/Frontend/Driver/generic-numeric-widths.co>`_
use ``int<_>``, ``unsigned int<_>`` and ``float<_>`` as type parameter bounds.
A typed argument supplies the width for a literal in the same call.
For example, ``sum(2, typed)`` takes two 12-bit unsigned integers when
``typed`` has type ``unsigned int<12>``. A compatible result type can also
supply the width. In ``unsigned int<97> wide = keep(1 << 80);``, the
compiler performs the shift at 97 bits. The count keeps its own type.

The `random number tests <Tests/Frontend/Driver/stdlib-random.co>`_
exercise both scalar and range overloads. In
``float<64>? sample = rng.nextFloat();``, the call produces a 64-bit float
and assignment wraps it in a nullable value. The
`wide integer test <Tests/Frontend/Driver/stdlib-random-wide.co>`_
checks a seeded stream by combining 1,024 words into one 65,536-bit integer.

The checker examines `writes inside a loop <Frontend/src/semantic/control_flow/loop_writes.co>`_
before checking a repeated condition. For example, in
``while (item != null) { item = next(); }`` the condition must read the
presence tag on every iteration, even if ``item`` started with a value.
A call can also clear a field through an alias, so a later read may
need another presence test.

For a generic function or a method on a generic struct or class, the checker
records the declaration, concrete receiver and type arguments. Each
distinct combination gets its own signature and expression facts.
Recursive calls reuse the existing signature. The
`generic instance checks <Frontend/src/semantic/generics/instances.co>`_ also
follow calls between templates to catch expanding recursion such as
``grow<T>()`` calling ``grow<T[]>()``, even if nobody calls ``grow``.

After body checking, the `struct storage checker
<Frontend/src/semantic/declarations/struct_storage.co>`_ follows fields with their type
arguments substituted. In ``Cell<Cell<int>>``, the inner cell holds an integer
and the path ends. In the `recursive storage test
<Tests/Frontend/Semantic/recursive-storage-modules.test>`_, each module
declares a private ``Item`` with a field of type ``Cell<Wrap<Item>>``.
Following the fields leads back to the same cell. The checker keeps the
two ``Item`` declarations distinct and reports ``C3080`` at the field in the
first imported module.

When a type argument is a function, the checker compares its parameter
and result types. In the `callback array example
<Tests/Frontend/Driver/growable-function-arrays.co>`_,
``last(twice, addOne)`` and ``last(saved)`` share one specialization.
The first call returns ``addOne`` and the second returns ``twice``.

The `state checker <Frontend/src/semantic/states/tables.co>`_ matches
implementations to their host's contracts. It checks the initial payload
and each transition against the declared type. When the active states
are known, an unavailable or ambiguous call produces ``C3130``. Otherwise
the runtime checks the call after evaluating its arguments and defaults.

In the `Number type tests <Tests/Frontend/Driver/number-type-tests.co>`_,
a successful ``x is Amount`` lets the checker resolve ``x.n`` on that
path. A successful ``x is Readable`` gives access to the interface
method ``x.read()``. The `branch checker <Frontend/src/semantic/control_flow/branches.co>`_
keeps only the proofs shared by all paths that reach a join.
The `narrowing rules <Frontend/src/semantic/body/narrowing.co>`_ use
those proofs to select the type of a read. Reassigning ``x`` discards
its previous view. The ``x::type`` provider still reports the declared
type, including the nullable suffix.

The `operator checker <Frontend/src/semantic/operators/operators.co>`_
passes both operand types to `overload selection
<Frontend/src/semantic/operators/selection.co>`_, which considers either
operand as the receiver. For example, ``operator -(int n, self)``
on ``Counter`` handles ``42 - counter``. An exact match wins over a
conversion. Equally specific matches produce ``C3094``. When no binary
overload applies, an operand can supply a value through a selector such
as ``operator<int<auto>> +()``. The checker records that conversion
separately so the operand can itself be a call. See the
`binary checker guide <../Documentation/compiler/internals/Frontend.rst#checking-binary-operators>`_ and the
`operator and equality rules <../Documentation/language/expressions/Operators.rst#operator-overloads-and-equality>`_.

The `constant evaluator <Frontend/src/semantic/constants/evaluation.co>`_ checks
all branches of a declaration and evaluates only the selected arm of
``if`` and the necessary operands of ``&&`` and ``||``. For example, the
`named constants program <Tests/Frontend/Driver/Inputs/constants/main.co>`_
can skip a division by zero or a function call in an unused branch.
An evaluated call that requires runtime code produces ``C3150``.
A cyclic dependency between constants or through a function signature
produces ``C3151``.

The checker resolves `named array dimensions <Frontend/src/semantic/constants/array_indices.co>`_
before comparing signatures. A dimension can use a later declaration,
an imported constant or a constant on a type. The
`string size program <Tests/Frontend/Driver/Inputs/string-size.co>`_
uses the Unicode scalar count of a concatenation as a parameter length.
The `enum constants program <Tests/Frontend/Driver/enum-constants.co>`_
uses the case count, a converted tag and a case name to check array reads.
It also reads payloads from case arguments and header defaults.

Emit a program
--------------

Use Cloth 0.1.6 to generate objects for this runtime. Objects from the
0.1.4 and 0.1.5 releases remain compatible. See
`runtime compatibility <../Documentation/compiler/driver/Objects.rst#runtime-compatibility>`_
before reusing prebuilt libraries.

From the repository root, compile `a two-argument call <Tests/Backend/Inputs/bootstrap_add.co>`_
and link the resulting object. The program returns 42.

.. code-block:: sh

   compiler="$PWD/build/cloth"
   runtime="$PWD/build/lib/cloth/$("$compiler" --print-target)/libcloth_runtime.a"
   source_file=Compiler/Tests/Backend/Inputs/bootstrap_add.co
   "$compiler" --kind executable --src "$source_file" --emit llvm-ir -o build/add.ll
   "$compiler" --kind executable --src "$source_file" --emit-object build/add.o
   cc build/add.o -o build/add
   build/add

``--emit`` accepts ``llvm-ir``, ``assembly`` and ``object``. Without ``-o`` or
``--output``, the output replaces the source extension with ``.ll``, ``.s``
or ``.o``. With ``--src``, the default kind is ``library``. Specify
``--kind executable`` when compiling a program. Use
``--kind executable`` alone to check the entry point without writing
a file. Use ``--print-target`` to see the default
triple. On x86, ``--target-bits 32`` or
``--target-bits 64`` selects the pointer width. ARM64 supports 64-bit
native output. See `target width <../Documentation/compiler/Flags.rst#target-width>`_
for the distinction between type checking and native target support.

The driver checks the destination against the entry file, imports and C
sources before lowering. LLVM generates the output in memory. The
`output writer <Frontend/src/file/output_file.co>`_ writes a temporary file
in the destination directory and replaces the destination only after the
write and close succeed. A failed write reports ``C0013`` and leaves any
previous output intact.

The `program lowering pass <Backend/src/program_lowering.co>`_ starts
with the checked entry point or the library's exported functions.
The `function table <Backend/src/program/functions.co>`_ keeps one LLVM
declaration for each reachable specialization and queues local bodies
for lowering. Primitive methods get a separate body for each receiver
type. The `call lowering pass <Backend/src/lowering/calls.co>`_
evaluates written arguments in source order, then passes them in
parameter order to the selected specialization. Omitted arguments use
helpers that receive the earlier parameters. For ``T::new()``, the
`constructor bound <Tests/Frontend/Driver/Inputs/generic-specialization.co>`_
supplies the argument names and defaults. The concrete class supplies
the constructor body.

In the `argument order test <Tests/Frontend/Driver/call-results.test>`_,
``pick(c = mark(1), a = exit(7), b = mark(3))`` prints 1 and exits with
status 7. The checker still verifies the type of ``mark(3)``. At runtime
the exit skips that argument, the omitted default and the body of ``pick``.

In the `variadic example <Tests/Frontend/Driver/Inputs/variadic_parameters/main.co>`_,
``sum(1, 2)`` and ``sum([1, 2])`` both pass one array to ``sum(int... numbers)``.
The `overload checker <Frontend/src/semantic/expressions/overloads.co>`_ prefers
a matching direct call. The `argument checker <Frontend/src/semantic/expressions/arguments.co>`_
can collect the remaining positional arguments into a final variadic
parameter. An omitted parameter uses its default when
available, so ``defaults()`` returns 42 and ``defaults([])`` returns zero.
Pass the whole array when naming the argument, calling through a
function value or supplying a variadic parameter that comes before
another parameter. For example, ``add([10, 11, 12], 33)`` returns true.

The `type function example <Tests/Frontend/Driver/type-functions.co>`_
stores ``Box<int>.of`` in a local variable. The function value retains
the specialization of ``Box``, so calling it with 41 produces a
``Box<int>`` whose ``get()`` method returns 41.

The `binding table <Backend/src/lowering/storage/bindings.co>`_
tracks bindings by declaration, so an inner binding can shadow an outer
one. Ordinary immutable scalars and ranges use their LLVM values directly.
Mutable locals and arrays normally use slots in the function's entry block.

In the `memory example <Tests/Frontend/Driver/stdlib-memory.co>`_,
two aliases keep referring to an instance as it moves through a generic
function. The receiving local owns it until scope exit. See
`automatic cleanup <../Documentation/language/objects/Ownership.rst#automatic-cleanup>`_.

The `ownership checker <Frontend/src/semantic/ownership/ownership.co>`_
tracks moves and checks direct calls to functions that consume a class
parameter. The `lifetime checker <Frontend/src/semantic/ownership/move_lifetime.co>`_
reports ``C3161`` when a path reaching a use already moved the binding.
The `argument lowerer <Backend/src/lowering/calls/arguments.co>`_ keeps pending
owners alive until `dispatch <Backend/src/lowering/calls/dispatch.co>`_.
If a later argument exits early, the caller releases them. Exact aggregate
moves into internal functions can pass a stack slot and reuse the original
buffers.

The `borrow checker <Frontend/src/semantic/ownership/storage_borrows.co>`_ tracks
which storage a pointer or reference denotes. For example, ``int& r = n;``
aliases a writable integer, ``int& view := n;`` gives a read-only view,
and ``def p = &n;`` lets ``*p`` read or write the original slot. A nullable
slot retains its presence tag when borrowed, even inside a branch that
has already checked the value. Returning the address of a local is an error.

An assignment such as ``*p = value;`` selects its destination before
evaluating ``value``. If that evaluation redirects ``p``, the write still
updates the original slot. The `nullable storage example
<Tests/Frontend/Driver/Inputs/storage_refs/nullable_storage.co>`_
reads both slots after such a write. When two branches give a pointer
different targets, the checker keeps only facts true on both paths.

The `storage lowering pass <Backend/src/lowering/storage/borrows.co>`_
uses a plain address when that is sufficient. It can also carry an
object handle, an array generation or a pointer to the original numeric
bounds. A write through a reference result checks those bounds before
storing. Access through an invalidated array element or a deleted
instance reports a runtime error.

For a direct update to a constrained binding, the checker uses the
last known value when it can prove the result. In the `read-only
pointer example <Tests/Frontend/Driver/Inputs/storage_refs/read_only_pointers.co>`_,
``bounded += 2;`` takes the value from 40 to 42, the inclusive upper
bound. The generated code needs no range check for that update.
A known violation produces ``C3144``. If another write could have
changed the value, the generated code checks the range at runtime.

Compile and run the `pointer argument example
<Tests/Frontend/Driver/Inputs/storage_refs/pointer_parameters.co>`_
on the host. The expected exit status is 42.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/storage_refs/pointer_parameters.co \
       --emit-object build/pointers.o
   cc build/pointers.o "build/lib/cloth/$("$compiler" --print-target)/libcloth_runtime.a" \
       -lm -o build/pointers
   build/pointers

Functions, methods and conditional expressions can produce
`multiple results <../Documentation/language/expressions/Calls.rst#return-values-and-bindings>`_.
For a function declared with ``fn<int,bool>``, use ``int n, bool ok = read();``
to receive both values or ``def n, _ = read();`` to keep only the first.
A shared type as in ``int x, y = next();`` expects one value and copies it
to both bindings. A `deferred binding
<../Documentation/language/statements/Bindings.rst#deferred-bindings>`_
such as ``int x, int y = { return readPair(); };`` runs the block on
every read of either name.

The `result lowering pass <Backend/src/lowering/results.co>`_ packs
multiple results into one LLVM struct. It captures each value from left
to right before the first store, so ``a, b = b, a;`` swaps two values.
Each returned string or array has its own cleanup, including values
discarded with ``_``. Writing ``read() -> void`` runs the call and discards
all its results. Returning a void call from a function that promises
one result reports ``C3032`` at the call.

The `scalar pass <Backend/src/lowering/numerics/scalars.co>`_ handles integers,
floating-point numbers, booleans and characters. It supports arithmetic,
remainder, powers, comparisons, bitwise operations, shifts, numeric casts,
compound assignments and postfix updates. Integer and floating-point
types expose ``::min`` and ``::max``. Numeric methods such as ``.smaller()``
and ``.clamp()`` use the receiver's width and signedness for each
``self`` parameter. Booleans and characters support ``.toInt()``.

The `primitive method checker <Frontend/src/semantic/primitives/primitive_methods.co>`_
uses the selected library signature. For example, ``n.toStringRadix(36 + 1)``
reports ``C3074`` because the integer argument must be between 2 and 36.
A `replacement library <Tests/Frontend/Driver/numeric-methods.test>`_
can add a string overload with its own parameter names. The radix check
applies only to the integer overload.

The `type metadata pass <Backend/src/lowering/type_metadata.co>`_ gives
each type a shared record. For example, ``int<42>::type::width`` is 42.
A function receiving a ``typeinfo`` value can read the same field at
runtime. Asking for the width of a nonnumeric type through that
parameter raises a runtime error. For a generic class, ``value::type::str``
uses the same spacing as the LLVM type name, as in ``Map<int, int>``.

The compiler can use a fixed extent or rank in a named constant.
For example, ``const usize ROWS = int[2]?[3]::type::extent;`` gives
``ROWS`` the value 2. The
`metadata constant test <Tests/Frontend/Driver/type-metadata-constants.co>`_
uses these values as array dimensions, indices and range bounds.

The `constant lowering pass <Backend/src/lowering/constants.co>`_ uses
the checked value directly. It preserves the declared integer width,
rounds floating-point values at the selected precision and keeps the
upper bound's inclusion flag. The
`range constants program <Tests/Frontend/Driver/Inputs/constants/ranges.co>`_
copies a range, changes the copy and iterates over the original bounds.
It returns 42. Passing ``overflow`` violates the named constraint and
produces a runtime error.

`Boxing a number <Backend/src/lowering/numerics/number_box.co>`_ preserves the
primitive type for equality and ``is`` tests. The runtime encodes a plain
``int`` in the handle itself. Other widths and floating-point types use
descriptors with type tags and comparison functions. If both operands
hold class instances, their equality operators can run through dynamic
dispatch.

Boxing a `constrained binding <../Documentation/language/statements/Bindings.rst#querying-the-constrained-state>`_
also copies the bounds and the upper bound's inclusion flag. For
``Number saved := if (flag) x else y;``, the compiler boxes the selected
binding before the branches merge. Equal values can therefore give
different answers to ``saved::accepts(4)``. A plain integer copy or an
arithmetic expression such as ``x + 0`` loses the constraint.

The `constraint state program <Tests/Frontend/Driver/Inputs/binding-constraint-state.co>`_
calls ``accepts`` on primitive bindings, boxed values and a class that
publicly attaches ``Constrained``. It returns 42 with ``valid``. With
``inactive`` the receiver has no active implementation. With ``ambiguous``
two active states supply the method. Both calls produce a runtime error.
Writing ``value::Constrained::accepts(candidate)`` selects the implementation
from that state.

The `string pass <Backend/src/lowering/text/string_value.co>`_ stores a UTF-8
data pointer, a byte length and an optional owner. Literals live in
read-only globals. Copies of runtime strings retain their owner, so a
substring can outlive the original binding. This also works for nullable
strings, struct fields and array elements. The ``::size`` provider counts
Unicode scalars. For example, ``"é\0😀"::size`` is 3.

Use ``+`` or ``+=`` to concatenate strings and ``==`` or ``!=`` to compare
their contents. `Interpolation <Backend/src/lowering/text/interpolation.co>`_
uses the receiver's ``::str`` operator and formats array elements
recursively. If a `partial standard library <Tests/Frontend/Driver/primitive-text.test>`_
omits the boolean formatter, ``print(true)`` reports ``C3049`` even when
the console module is available. An enum without a custom ``::str`` uses
its case name.
An integer cast reads the unsigned case tag. The same tag selects an
`enum field <Backend/src/lowering/enum_value.co>`_ from a constant table.
Fields containing growable arrays or boxed numbers use initializer
functions so each read gets its own value.

The backend checks a field's layout when it first lowers a read. In the
`oversized payload test <Tests/Frontend/Driver/emit-object-errors.test>`_,
each extent fits in ``usize``, but the full array exceeds the target address
space. Checking the declaration succeeds. Emitting code for
``Mode.On.values`` reports ``C4040`` at that expression.

The compiler compiles the standard library's
`string and character methods <Stdlib/StandardLibrary/src/std/primitive.co>`_
and lowers their `intrinsics <Backend/src/lowering/text/intrinsics.co>`_
to runtime calls. For example, ``"é😀".charAt(1)`` returns ``'😀'``.

The `control-flow pass <Backend/src/lowering/control_flow.co>`_ handles
short-circuit ``&&`` and ``||``, conditional values, ``else if`` chains,
matches, guarded jumps, ``while``, ``do`` … ``while``, ``break`` and
``continue``. For example, the `compiler entry point <Frontend/src/main.co>`_
uses ``return 1 |options == null|;`` to stop when option parsing fails.
The following match can read ``options.mode`` directly. Its arms cover
every mode, so adding a mode requires updating the match.

A `range loop <Backend/src/lowering/ranges/iteration.co>`_ takes an inline or stored
numeric range. With an explicit step, the endpoints can appear
in either order. For example, ``for (def i <- 8..0; i -= 2)`` visits
8, 6, 4 and 2. A ``continue`` still runs the step. Endpoints run in
source order. If the first returns from the function, the second
endpoint and the loop body are skipped. Range syntax constructs the
standard ``Range`` even inside a namespace that declares its own ``Range``.

When checking whether a function returns on every path, the compiler uses
known numeric comparisons and the possible outcomes of ``&&`` and ``||``.
In the `integer storage example <Tests/Frontend/Semantic/integer-storage.co>`_,
``int<12>::size`` is the storage size in bytes (2), while
``int<12>[3]::size`` is the number of elements (3). Both comparisons in
``check()`` are true, so the function needs no trailing return.
Both arms must still type-check, and ``step(n) || true`` still calls
``step(n)`` once.

In ``n += step``, the loop saves ``n`` after the body runs and then
evaluates ``step`` once. An
`overloaded operator <Tests/Frontend/Driver/Inputs/bootstrap-range-steps.co>`_
such as ``operator +(int left, self)`` returns the next counter value.
A built-in integer addition, subtraction or multiplication stops the loop
on overflow. For counters wider than the target word, multiplication,
division and remainder use the runtime's 32-bit word operations. If the
counter stays unchanged and the loop would repeat, the runtime reports
that the update made no progress.

When an operand always transfers control, the compiler emits its effects
and skips operations that need its value. In the
`early return example <Tests/Frontend/Driver/Inputs/operand-exits.co>`_,
both branches return from ``typeTest`` before the ``is`` test or ``.toInt()``
can run.

`Stored ranges <Backend/src/lowering/ranges/value.co>`_ have two numeric
endpoints and a byte-sized flag. For example, ``def r = 1..4`` excludes
4 until ``r.inclusive = true``. You can read and update ``r.start`` and
``r.end``, test membership with ``x : r`` or ``x is r``, compare ranges
for equality and pass them to and from functions.

The built-in range operators use the public ``std::Range<T>`` declared in
``std/range.co``. Its fields must be ``T start``, ``T end`` and ``bool inclusive``
in that order. A generic function can use ``T: Number``, but each concrete
endpoint must be a numeric scalar. A class that implements ``Number``
doesn't qualify. The checker also rejects a floating endpoint it can
prove is infinite or NaN, as in ``1.0 .. (1.0 / 0.0)``.

A separately compiled library can return a range by value. In the
`interval example <Tests/Frontend/Driver/stdlib-range.test>`_,
the library returns ``std::range(12, 16, true)``. The caller steps by two
and sums 12, 14 and 16 to get 42.

The `struct pass <Backend/src/lowering/structs/value.co>`_ uses the checker's
field order for positional literals, nested reads and writes. You can pass
and return structs by value. Each concrete generic type gets its own
layout. For example, ``Box<int>`` and ``Box<bool>`` can appear in one function.
An empty struct occupies one byte.

A `method call <Backend/src/lowering/structs/receiver.co>`_ on a mutable
struct can update its fields through ``self``. On an immutable value, the
method works on a copy. When a receiver is an element of a growable
array, the runtime checks that its buffer is still valid after evaluating
the arguments. The `default equality operator <Backend/src/lowering/structs/equality.co>`_
compares fields in order and stops at the first mismatch. A declared
operator takes precedence.

An overloaded ``&&`` or ``||`` evaluates both operands in source order.
When a selector supplies a boolean for the built-in operation, the
right operand still short-circuits. The
`logical operator test <Tests/Frontend/Driver/Inputs/logical-context.co>`_
records which calls run in each case.

For ``items[i] += amount()``, the
`index operator pass <Backend/src/lowering/operators/indexing.co>`_
evaluates ``items`` and ``i`` once. It checks the index before the getter
and again before the setter because ``amount()`` can invalidate it.
A dedicated update on a class element mutates the captured object and
skips the setter. The
`indexed update test <Tests/Frontend/Driver/Inputs/operator-dispatch.co>`_
exercises both paths.

The `class lowering pass <Backend/src/class_objects.co>`_ represents
each instance by a 64-bit runtime handle on both target widths.
``Box<int>::new(42)`` evaluates the arguments and any defaults before
allocating the instance. The
`constructor <Backend/src/lowering/objects/construction.co>`_ initializes the
base class first, then the fields in declaration order. A secondary
constructor delegates to the primary constructor on the same handle.

The `field lookup <Backend/src/lowering/objects/fields.co>`_ saves the
receiver handle for the `access check <Backend/src/lowering/objects/access.co>`_.
In ``bag.rows[i].n = change(bag);`` the call can delete ``bag`` or replace
its rows. Before storing, the
`array lowering pass <Backend/src/lowering/arrays/place.co>`_ checks the
captured owner and locates the cell again using the original index.
The `fixed array test <Tests/Frontend/Driver/fixed-array-owner-checks.co>`_
also checks that destroying the owner in the first subscript stops the
write before the second subscript runs.

Virtual and interface calls look up a method on the actual instance.
The declared receiver type selects the overload and its argument defaults.
The `inheritance checker <Frontend/src/semantic/declarations/inheritance.co>`_ groups
public interface methods by name and parameter types. A more specific
interface can replace an inherited default body. A class can provide its
own implementation with ``override``. In the
`conflicting defaults example <Tests/Frontend/Semantic/interface-defaults.co>`_,
neither interface replaces the other's ``choose`` method. The checker
reports ``C3124`` at ``Both`` and marks both method declarations.

The `object comparison pass <Backend/src/lowering/objects/equality.co>`_
compares handles directly for ``===``. When a base class or interface
hides a concrete ``==`` or ``!=`` operator,
`reference equality <Backend/src/lowering/operators/reference_equality.co>`_
checks the runtime types of both operands. It selects the most specific
applicable overload and falls back to handle identity. Two absent
nullable values compare equal without invoking an operator.
Cleanup runs destructors from the derived class back to the base
and releases managed fields. Copies of the handle still refer to the
deleted instance. Reassigning one copy leaves the others unchanged.

For an ordinary class local, ``Parent::new(std::move(child))`` transfers
the child to the parent. In ``take(std::move(child))``, the
`function parameter <../Documentation/language/objects/Ownership.rst#passing-ownership-to-a-function>`_
owns the child. A later use of ``child`` produces ``C3161``. See `Moving a class instance
<../Documentation/language/objects/Ownership.rst#moving-a-class-instance>`_.

In ``show(Box::new)``, the parameter owns the box. Unless ``show`` returns
it or transfers ownership, the box is destroyed before the caller resumes.
An unclaimed instance lives until the end of its statement. See `temporary instances
<../Documentation/language/objects/Ownership.rst#temporary-instances>`_.

In the `deleted alias example <Tests/Frontend/Semantic/deleted-alias.co>`_,
the `class lifetime checker <Frontend/src/semantic/ownership/object_lifetime.co>`_
reports ``C3092`` at ``alias.value`` and marks the call to ``list.clear()``.
When every path reaching an access destroys the instance, the diagnostic
marks each release site. Otherwise the runtime checks the handle on
access. See `object ownership <../Documentation/language/objects/Ownership.rst>`_.

The `owning list checker <Frontend/src/semantic/ownership/collections.co>`_
tracks the object through copies of its handle. In the
`ownership example <Tests/Frontend/Semantic/ownership-flow.test>`_,
``list.append(move(item))`` gives the list ownership of the object that
``alias`` refers to. The checker reports ``C3138`` at ``list.append(alias)``
and marks the original call to ``append``. Removing an entry with
``removeAt`` transfers ownership to the result.

An instance can have several `named states <../Documentation/language/objects/States.rst>`_.
The nearest ``default`` in the class hierarchy is visible to field
initializers. After the fields are ready, the constructor evaluates the
default payload and runs the state's ``init`` block.

In the `player example <Tests/Frontend/Driver/Inputs/active-states.co>`_,
``p -> Playing(41)`` and ``p -> Muted(null)`` activate two implementations
of ``status``. Use ``p::Playing::status()`` to choose one. After
``p <- Muted``, ``p::status()`` selects the only remaining implementation.
The `state lowering pass <Backend/src/lowering/objects/states.co>`_ saves
the payload on entry to a method. A method can leave or replace its own
state and still read the original payload through ``state``.

`Nullable values <Backend/src/lowering/nullable/value.co>`_ pair a presence
byte with the payload. An ``int?`` can hold zero or ``null``, and a ``bool?``
can hold ``false`` or ``null``. After a successful ``x != null`` test, a read
of ``x`` gives its payload. Assigning ``null`` to a mutable ``x`` clears the
tag. `Nullable equality <Backend/src/lowering/nullable/equality.co>`_
treats two absent values as equal and calls a struct's equality operator
only when both operands are present.

For ``float? x``, ``x -> int?`` converts a present value and preserves
``null``. Casting directly to ``int`` requires a check such as
``if (x != null) x -> int else 0``. Without that check, the
`nullable cast test <Tests/Frontend/Driver/nullable-float.test>`_
reports ``C3062`` at the cast.

`Guarded access <Backend/src/lowering/nullable/guarded_access.co>`_ evaluates
the receiver once. In ``sample?.read(index()) ?: 7``, an absent sample
skips both calls. The fallback runs only if the guarded result is absent.
For a mutable array of nullable counters, ``items[i]?.add(2)`` updates
the selected counter in place. If an argument could clear the array
before the method runs, the checker reports ``C3062`` at the receiver.
In ``bag?.items.append(42)``, a present bag receives the new item in
its stored array. If ``items`` can also be absent, write
``bag?.items?.append(42)`` to check both values.

The compiler supports arrays of scalars, numeric ranges and structs.
Both the whole array and individual cells can be nullable.
For example, ``int?[2]`` has two nullable cells and ``int[2]?`` can be
absent as a whole. The `array storage pass <Backend/src/lowering/arrays/storage.co>`_
keeps ``def a = [1, 2]`` inline as ``int[2]``. Write ``int[] a = [1, 2]``
for a growable array. Both forms support ``::size``, `checked indexing
<Backend/src/lowering/arrays/access.co>`_, indexed updates, `array equality
<Backend/src/lowering/arrays/equality.co>`_, iteration, arguments and
return values. Growable arrays also support
`mutations <Backend/src/lowering/arrays/mutations.co>`_ through
``reserve``, ``append``, ``insert``, ``removeAt`` and ``clear``.

`Rectangular arrays <Backend/src/lowering/arrays/rectangular.co>`_ can mix fixed
and growable dimensions. For example, ``int[][2]`` can grow by adding
two-element rows. An ``int[][]`` starts with an unknown row width when
initialized with ``[]``. Appending ``[]`` establishes a width of zero.
Clearing the array removes all rows and preserves the width. The checker
reports ``C3038`` for a ragged literal such as ``[[1, 2], [3]]``. The
runtime checks widths that depend on values computed by the program.

In ``int[2]?[1]``, either row can be absent. The value ``[null, [42]]``
has two rows and only the second contains an integer. Converting it
to ``int[]?[]`` preserves both presence tags and the width of one.
An ``int[]?[]`` initialized with ``[null]`` has no known width yet. A present
empty row sets the width to zero. The
`nullable row test <Tests/Frontend/Driver/Inputs/growable-nullable-rows.co>`_
checks that width even after the last present row is cleared.

After checking ``rows[1] != null``, the program can read ``rows[1][0]``.
A named constant equal to 1 identifies the same slot. The
`index checker <Frontend/src/semantic/constants/array_indices.co>`_ also recognizes
when an insertion or removal occurs strictly after that slot.
In ``rows[i]?.reserve(capacity)``, the index runs once and the capacity
expression runs only for a present row. The
`guarded mutation test <Tests/Frontend/Driver/Inputs/guarded-array-mutations.co>`_
counts those evaluations.

Array copies are independent. A `loop over an array <Backend/src/lowering/arrays/iteration.co>`_
visits the values present when iteration starts, even if the loop body
clears the source. A loop over a standard collection calls its
``foreach`` operator once and reads the values from the returned
`snapshot <Stdlib/StandardLibrary/src/std/collections.co>`_.
The loop binding uses the same conversions as an assignment. For
example, iterating over nullable integers with a ``bool?`` binding
preserves the distinction between null, zero and nonzero values.
The compiler releases owned buffers on scope exit, including paths
that return, break or continue.

Struct copies also preserve independent array contents. The
`aggregate storage pass <Backend/src/lowering/storage/aggregates.co>`_
keeps fixed arrays inline in values and gives each stored field its own
backing cells. The `buffer helpers <Backend/src/lowering/ownership/buffers.co>`_
copy growable fields before releasing the old destination, even for a
self-assignment.

The `aggregate ownership pass <Backend/src/lowering/ownership/aggregates.co>`_
tracks class instances in array elements and struct fields. Passing
``items`` copies its storage and gives the parameter aliases. Passing
``std::move(items)`` consumes the binding and gives the parameter the
value and its owned children. Other aliases stay borrowed. See
`Moving arrays and structs <../Documentation/language/objects/Ownership.rst#moving-arrays-and-structs>`_.

Fixed and growable arrays can contain structs with their own array fields.
For example, a ``Row`` in a ``Row[]`` can hold both an ``int[2]`` pair and
an ``int[]?`` buffer. The `element callbacks <Backend/src/lowering/arrays/cells.co>`_
give each inserted row independent storage. A row returned by
``rows.removeAt(i)`` keeps its contents after ``rows.clear()``.

In the `array of structs example
<Tests/Frontend/Driver/Inputs/array-of-struct-values.co>`_,
``Row[2][0]`` still has two rows. Iteration visits both rows, but the
`aggregate storage pass <Backend/src/lowering/storage/aggregates.co>`_
can skip the copy loop because neither row contains a cell.

For an `indexed assignment <Backend/src/lowering/arrays/place.co>`_ such as
``rows[i].pair[j] = next()``, the compiler evaluates both indices once.
If ``next()`` resizes ``rows``, the write uses the current buffer and checks
that row ``i`` still exists. A method call borrows the original receiver.
If an argument invalidates that receiver, the runtime reports an error.

If an index returns from the function, evaluation stops there. The
`rectangular array example
<Tests/Frontend/Driver/Inputs/rectangular-array-write-values.co>`_
prints 1 through 7 and returns 42 before either call marked 99 can run.

Each nullable array field has a hidden
`shape record <Backend/src/lowering/arrays/shape.co>`_. Assigning ``null``
to ``grid.rows`` preserves its last known dimensions. A copy of ``grid``
remembers them too. For example, if ``rows`` held ``[[]]``, assigning
``[[42]]`` after setting the field to ``null`` fails the width check.
Replacing the whole struct with a fresh ``{null}`` lets the next assignment
establish a new width.

In the `enum constant example
<Tests/Frontend/Driver/Inputs/enum-aggregate-copy.co>`_,
``Inventory.Full.batch.cells`` starts with an empty shape record.
The first copy reads the field's nullable tag to tell whether the
array is present.

For programs with string operations, command-line arguments, growable
arrays, struct methods, struct equality or runtime checks, link the target's
``libcloth_runtime.a`` after the object. Floating-point remainder and
power can also require ``-lm``. The
`primitive float test <Tests/Frontend/Driver/Inputs/primitive-floats.co>`_
exercises rounding, comparisons and checked conversions. With
``runtime`` set to the archive path, the following program returns 42.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/primitive-floats.co \
       --emit-object build/floats.o
   cc build/floats.o "$runtime" -lm -o build/floats
   build/floats

The `array traversal test <Tests/Frontend/Driver/Inputs/growable-array-traversal.co>`_
clears its source array in the loop and still returns the sum of the
three original elements, 42.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/growable-array-traversal.co \
       --emit-object build/traversal.o
   cc build/traversal.o "$runtime" -o build/traversal
   build/traversal

The `array of structs test <Tests/Frontend/Driver/Inputs/array-of-structs.co>`_
copies a row, replaces the original and returns 42 from the saved copy.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/array-of-structs.co \
       --emit-object build/rows.o
   cc build/rows.o "$runtime" -o build/rows
   build/rows

The `guarded field test <Tests/Frontend/Driver/Inputs/guarded-struct-field.co>`_
checks that ``sample?.value ?: 7`` preserves zero, uses 7 for an absent
sample and returns 42 for the last sample.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/guarded-struct-field.co \
       --emit-object build/guard.o
   cc build/guard.o -o build/guard
   build/guard

The `rectangular array test <Tests/Frontend/Driver/Inputs/growable-rectangular-array.co>`_
changes a matrix, converts between fixed and growable dimensions and
returns 42 from a saved copy.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/growable-rectangular-array.co \
       --emit-object build/matrix.o
   cc build/matrix.o "$runtime" -o build/matrix
   build/matrix

The `managed element test <Tests/Frontend/Driver/Inputs/managed-array-cells.co>`_
copies nested buffers, updates a field across a resize and returns 42
from a pair removed before the array is cleared.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/managed-array-cells.co \
       --emit-object build/cells.o
   cc build/cells.o "$runtime" -o build/cells
   build/cells

The entry point can take no parameters, ``string[] args`` or
``string[]? args``. Without command-line arguments the array is empty
and the nullable form receives ``null``. The
`string test <Tests/Frontend/Driver/Inputs/bootstrap-strings.co>`_
returns 42 with no arguments or with the Unicode argument below.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/bootstrap-strings.co \
       --emit-object build/strings.o
   cc build/strings.o "$runtime" -lm -o build/strings
   build/strings
   build/strings 'λ😀'

The `generic calls test <Tests/Frontend/Driver/Inputs/bootstrap-generics.co>`_
imports a recursive function, calls methods on two specializations of
``Pair<T>`` and returns 42. The
`multiple results test <Tests/Frontend/Driver/Inputs/bootstrap-results.co>`_
swaps values, reads a deferred pair and checks that clearing one returned
array leaves the other intact. It also returns 42. The
`Hello World program <Tests/Frontend/Driver/Inputs/println.co>`_
calls ``std::println("Hello, world!")`` and exits with status zero.

.. code-block:: sh

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/bootstrap-generics.co \
       --emit-object build/generics.o
   cc build/generics.o "$runtime" -lm -o build/generics
   build/generics

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/bootstrap-results.co \
       --emit-object build/results.o
   cc build/results.o "$runtime" -lm -o build/results
   build/results

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/bootstrap-classes.co \
       --emit-object build/classes.o
   cc build/classes.o "$runtime" -lm -o build/classes
   build/classes

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/active-states.co \
       --emit-object build/states.o
   cc build/states.o "$runtime" -lm -o build/states
   build/states

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/bootstrap-operators.co \
       --emit-object build/operators.o
   cc build/operators.o "$runtime" -lm -o build/operators
   build/operators

   "$compiler" --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/println.co \
       --emit-object build/hello.o
   cc build/hello.o "$runtime" -lm -o build/hello
   build/hello

The `class test <Tests/Frontend/Driver/Inputs/bootstrap-classes.co>`_
reads a string from a generic box and returns 42. Run
``build/classes borrowed field`` to see the runtime reject a
method call whose argument destroys the object that owns the field.
The `method dispatch test <Tests/Frontend/Driver/Inputs/method-dispatch.co>`_
checks overrides, interface defaults and a generic method.
The player example returns 42. Run ``build/states ambiguous``
to see the runtime reject a call with two active implementations.
The `state payload test <Tests/Frontend/Driver/Inputs/bootstrap-states.co>`_
reads strings from an array after replacing and leaving its state.
The `operator test <Tests/Frontend/Driver/Inputs/bootstrap-operators.co>`_
updates a counter through a custom index, subtracts an enum value from
an integer and compares arrays of generic keys. It returns 42.

The `console example <Tests/Frontend/Driver/Inputs/stdlib-console.co>`_
prints an array as one value. For a call with several parts, the compiler
formats each part once and passes the resulting strings to the standard
library. An explicit ``ConsoleStream`` selects the output stream.

The `format checker <Frontend/src/semantic/expressions/format.co>`_ reads known
``std::format`` patterns with the runtime's
`format scanner <Runtime/include/cloth/format_spec.h>`_. It reports
``C3152`` for invalid specifiers, incorrect argument counts and incompatible
types when it can determine them at compile time. The runtime checks
dynamic patterns and array lengths. In the
`format example <Tests/Frontend/Driver/Inputs/stdlib-format.co>`_,
values of one type use the ordinary variadic function. For mixed types
such as ``std::format("%i %s", 42, "ok")``, the compiler specializes
``formatValue`` for each field.

The `file intrinsics <Backend/src/lowering/intrinsics/files.co>`_
open, read, write, seek and close files. A failed operation returns the
corresponding ``FileError`` case.

The `directory query <Tests/Frontend/Driver/Inputs/stdlib-path-directory.co>`_
uses ``Path.isDirectory()``. It returns ``true`` for a directory, ``false``
for a file or a missing path and ``null`` for other lookup errors.
The `directory listing <Tests/Frontend/Driver/Inputs/stdlib-path-entries.co>`_
uses ``Path.entries()`` to read the immediate child names. A private
``DirectorySearch`` owns the native handle. The runtime returns a
presence byte alongside the array, so an empty directory produces
``[]``. A failure to open, read or close the directory produces ``null``.

The `signature checker <Frontend/src/semantic/signatures.co>`_ verifies
the path and search bindings in `std/paths.co <Stdlib/StandardLibrary/src/std/paths.co>`_
before lowering. It reports ``C3136`` for an invalid or duplicate binding
even if the program never calls the function.

Compile a library and its client
--------------------------------

Pass ``--kind library --module-name NAME`` to export public functions.
Give the client the library's entry source with ``--extern NAME=PATH``
and link the two objects. The `Arithmetic library <Tests/Frontend/Driver/Inputs/native-library/api.co>`_
uses a private helper, two overloads and a default argument. Its client
returns 42.

.. code-block:: sh

   inputs=Compiler/Tests/Frontend/Driver/Inputs/native-library
   "$compiler" --kind library --module-name Arithmetic --src "$inputs/api.co" \
       --emit-object build/arithmetic.o
   "$compiler" --kind executable --extern "Arithmetic=$inputs/api.co" \
       --src "$inputs/main.co" --emit-object build/client.o
   cc build/client.o build/arithmetic.o -o build/client
   build/client

The `symbol encoder <Backend/src/native/symbols.co>`_ includes the module,
overload and target layout in the exported name. Supported signatures
include scalar, string and read-only byte buffer parameters and scalar,
string and scalar-field struct results.

Use ``--record-extern-interfaces`` to include the `interface records
<Backend/src/native_module.co>`_ Shuttle uses for prebuilt objects.
Each record includes `public constants and their values
<Backend/src/native/constants.co>`_. A change to an exported constant
can affect a caller even when the library's function signatures stay
the same. The `module tests <Tests/Frontend/Driver/Inputs/bootstrap_modules.py>`_
compare the emitted library and client objects for
`Build <Tests/Frontend/Driver/Inputs/constants/Build.co>`_ and
`Bounds <Tests/Frontend/Driver/Inputs/constants/Bounds.co>`_
on each available target width.

Libraries can also accept and return pointers and references to numeric,
boolean and character storage. The symbol records the order of nullable
and pointer layers, their read-only qualifiers and the parameter that
supplies a borrowed result. The interface also records where a default
pointer comes from. For example, in the
`pointer library <Tests/Frontend/Driver/Inputs/storage_refs/pointer_results_api.co>`_,
``throughDefault(p, q, r)`` returns ``r``. Omitting ``r`` selects ``q``,
and omitting both selects ``p``.

The `value library <Tests/Frontend/Driver/Inputs/value-ownership-api.co>`_
exports ``finish``, which updates a copy, and ``set``, which takes a writable
reference. The `module tests <Tests/Frontend/Driver/Inputs/bootstrap_modules.py>`_
compare both forms of the interface and the generated client code.

The caller and library use the same borrow descriptor across the module
boundary. This preserves object, array and constraint checks even when
only the caller knows the storage's origin. The following example builds
the library and its client separately. The
program returns 42. Passing ``array`` to the program exercises the runtime
check for an invalidated array element.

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

Compile C bindings
------------------

The `binding checker <Frontend/src/semantic/declarations/c_interop.co>`_ accepts
``bool``, ``usize``, signed and unsigned integers of 8, 16, 32 or 64 bits,
32-bit and 64-bit floats and ``final unsigned int<8>[]`` parameters.
A binding can return one scalar or ``void``. The
`Clang driver <Backend/src/clang_driver.co>`_ checks the C declarations
and bodies even during ``--check``. When emitting code, it compiles C to
bitcode and links it into the Cloth module through the LLVM C API.
Set ``CLOTH_CLANG`` to select a Clang executable compatible with LLVM.

Use ``--c-include DIR`` for additional header directories and
``--c-source FILE`` for companion sources. Both options can be repeated.
This `C binding example <Tests/Frontend/Driver/Inputs/c-interop/main.co>`_
calls a function defined in ``add.c`` and returns 42.

.. code-block:: sh

   inputs=Compiler/Tests/Frontend/Driver/Inputs/c-interop
   "$compiler" --kind executable --src "$inputs/main.co" --c-source "$inputs/add.c" \
       --emit-object build/binding.o
   cc build/binding.o -o build/binding
   build/binding

Read the tree
-------------

With ``-P``, the `parser <Frontend/src/parser/parser.co>`_ consumes the
`lexer's <Frontend/src/lexer/lexer.co>`_ tokens. It ignores newline tokens
and preserves the original source locations. Each line shows a node kind,
an optional value and a source span. Lines and UTF-8 byte columns start
at one. The end position is exclusive.

In the lexer example, find the ``lineBreak`` function. Its body compares
``ch`` with the newline and carriage return characters. Indentation shows
how the comparisons group under the logical OR.

.. code-block:: text

   ExpressionBody [13:29-13:55]
     BinaryExpression: || [13:31-13:55]
       BinaryExpression: == [13:31-13:41]
         NameExpression: ch [13:31-13:33]
         CharacterLiteral: 10 [13:37-13:41]
       BinaryExpression: == [13:45-13:55]
         NameExpression: ch [13:45-13:47]
         CharacterLiteral: 13 [13:51-13:55]

The `source unit <Frontend/src/ast/source_unit.co>`_ owns the tokens and
nodes. Starting at ``root()``, use ``node(id)`` to read a node and
``child(id, index)`` to visit its children in source order. The
`tree printer <Frontend/src/util/ast_printer.co>`_ uses this same interface.

Build the LLVM backend
----------------------

The `Backend library <Backend/src/api.co>`_ uses the LLVM C API. To build
just the library and its dependencies, run the following command from
the repository root.

.. code-block:: sh

   export C_INCLUDE_PATH="$(llvm-config --includedir)${C_INCLUDE_PATH:+:$C_INCLUDE_PATH}"
   build/shuttle/debug/shuttle build backend --manifest-path Compiler

Shuttle prints the path to ``backend.o``. The
`Frontend API <Frontend/src/api.co>`_ exposes the checked program and
syntax types to Backend. The driver owns the program and keeps all
source units alive until lowering finishes. The
`backend test <Tests/Backend/bootstrap-llvm.test>`_ shows how to
compile a separate consumer and link Backend, Diagnostics, Support,
the Cloth runtime and LLVM. Without `toolchain.c <Bootstrap/toolchain.c>`_,
a standalone consumer that calls ``targetTriple`` gets LLVM's default target.

Create a `LoweredModule <Backend/src/lowered_module.co>`_ with the
triple from ``cloth --print-target`` and the pointer width used for
checking. Check ``valid()`` before lowering. The module checks LLVM's data
layout and verifies the IR before emitting LLVM IR, assembly or an object
file. The `output buffer <Backend/src/module/output.co>`_ owns its bytes
and can outlive the module. Keep all type, function and value references
within their originating module's lifetime. When the owner leaves scope,
its `module context <Backend/src/module/context.co>`_ releases the LLVM
module, context, target machine, builder and
`scratch buffers <../Documentation/compiler/internals/Backend.rst#llvm-reference-buffers>`_.
An early return after failed initialization needs no extra cleanup.

The `example consumer <Tests/Backend/Inputs/bootstrap_llvm.co>`_
declares both functions before building their bodies. It uses scalar
parameters, local slots, integer constants, addition, calls and returns
to build the equivalent of `a small Cloth program
<Tests/Backend/Inputs/bootstrap_add.co>`_. It constructs the functions
directly to exercise the `LLVM bindings
<../Documentation/compiler/internals/Backend.rst#llvm-bindings>`_ in isolation.

Install the first seed
----------------------

To build this checkout, start with the `cloth-0.1.6 seed
<https://github.com/iso2t/Cloth/releases/tag/cloth-0.1.6>`_ or newer.
On a fresh checkout, ``make`` installs the seed from the `latest full release
<https://github.com/iso2t/Cloth/releases>`_. Run ``make seed`` to
install or update just the seed. Subsequent builds reuse it offline.

The `seed tool <Bootstrap/seed.py>`_ downloads the release's ``seeds.json``
and its attestation. It uses `GitHub CLI
<https://cli.github.com/manual/gh_attestation_verify>`_ to verify that the
Bootstrap seeds workflow on ``master`` signed the manifest at the stated
commit. It checks the release ZIP and inner ZIP against the signed hashes
and verifies the packaged files, revision, host and versions of Cloth and
LLVM. It then compiles, links and runs a small program before installing
at ``Compiler/build/self-host/``.
The executable is named ``Bootstrap`` (``Bootstrap.exe`` on Windows).

If GitHub has no full release, an asset is missing or verification fails,
installation stops. An update keeps the existing seed in place until the
checks pass and prints its backup path on success. Only seeds installed
from a release carry the ``release.sha256`` marker. Move an installation
without this marker aside before switching to a release.

Install a seed offline
~~~~~~~~~~~~~~~~~~~~~~

For a published release, bring the host's outer ZIP and an independently
verified copy of ``seeds.json`` from the same release. Supply both paths
to install or update the seed without contacting GitHub.

.. code-block:: sh

   make seed SEED_ARCHIVE=/path/to/asset.zip SEED_MANIFEST=/path/to/seeds.json

The equivalent ``seed.py fetch`` options are ``--archive`` and ``--manifest``.
The installer checks both ZIP hashes and the release revision before
running the compiler.

For a separately built seed, use the inner ZIP and its trusted SHA-256
digest. The destination directory must not already exist. This command
installs a local seed without a release marker.

.. code-block:: sh

   python3 Compiler/Bootstrap/seed.py install /path/to/seed.zip --sha256 "$sha256"

Build from the release
----------------------

Run ``make`` to produce ``build/cloth``. The `Shuttle project <build.k>`_
selects the installed seed. The build passes the current standard library
and C runtime to Shuttle. Each bootstrap stage runs
``shuttle build --output-dir`` with a fresh temporary directory so another
build in the same checkout cannot replace its result before verification.
The `linker driver <Bootstrap/llvm-link>`_ links against the selected LLVM
installation and embeds the target triple.

Shuttle builds the compiler directly from the checkout. Both the installed
seed and a starter passed with ``--compiler`` must support the
`pipeline expressions <../Documentation/language/expressions/Pipelines.rst>`_
used in the compiler.
The `bootstrap script <Bootstrap/seed.py>`_ checks the starter's
``--version`` before invoking Shuttle. Some development builds reported
0.1.6 before they supported pipelines. If you have one of these builds,
run ``make seed`` followed by ``make bootstrap`` to rebuild from the release.

Compiler builds record runtime diagnostic paths relative to the checkout
or the bundled standard library. For example, a failed AST child lookup
points to `Compiler/Frontend/src/ast/source_unit.co <Frontend/src/ast/source_unit.co>`_.
This keeps the seed reproducible when another checkout builds it again.

Rebuild the compiler with itself
--------------------------------

Run ``make bootstrap`` to build stage 1 from the installed seed and use
stage 1 to build stage 2. A change to code generation can make these
executables differ. In that case stage 2 builds stage 3, which must match
stage 2 byte for byte. Only two consecutive matching builds can replace
the normal compiler. The installed seed stays unchanged.
Use ``make test-bootstrap`` to run the `regression suite
<../Documentation/contributing/Testing.rst>`_ after the comparison.

Build a seed archive
--------------------

Run ``make package-seed`` from a Git checkout. This applies the same
bootstrap comparison and packages the verified compiler with this revision's runtime,
standard library, licenses and file hashes. Look in ``build/seeds/`` for
the inner ZIP and its ``.sha256`` sidecar. The manifest identifies the
current Git commit. Use a clean revision for distribution.

Publish a seed release
----------------------

Open `Bootstrap seeds <https://github.com/iso2t/Cloth/actions/workflows/bootstrap-seeds.yml>`_,
choose **Run workflow** on ``master`` and enter a new release tag. Leave the
tag blank to build and verify the archives without publishing.

The `workflow <../.github/workflows/bootstrap-seeds.yml>`_ bootstraps the compiler
for each host, installs each archive in a fresh checkout of the same commit
and runs ``python Compiler/Bootstrap/seed.py verify`` with the freshly built
Shuttle. The rebuild must match the packaged executable byte for byte.
After all four hosts pass, the publish job generates and signs ``seeds.json``
and publishes the archives, manifest and attestation as the latest release.
