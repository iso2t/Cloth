.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Bootstrap compiler
==================

The bootstrap compiler is written in Cloth. Give it a UTF-8 ``.co`` or
``.clib`` file to print tokens, inspect the syntax tree, list declarations,
check the file and its imports, or emit native code for a small executable.

With `Shuttle <../Shuttle/README.rst>`_, the native Cloth compiler, its
runtime, Clang and the LLVM development libraries installed, run the
following commands from the repository root. On Unix, pass the
`LLVM linker driver <llvm-link>`_ to Shuttle with ``--cc``. It reads
``LLVM_CONFIG`` and ``CXX``, defaulting to ``llvm-config`` and ``c++``.
If Clang cannot find ``llvm-c/Core.h``, add the directory printed by
``llvm-config --includedir`` to ``C_INCLUDE_PATH``.

.. code-block:: sh

   shuttle run Bootstrap --cc Bootstrap/llvm-link -- Frontend/src/main.co
   shuttle run Bootstrap --cc Bootstrap/llvm-link -- -P Frontend/src/lexer/lexer.co
   shuttle run Bootstrap --cc Bootstrap/llvm-link -- -S Frontend/src/lexer/lexer.co
   shuttle run Bootstrap --cc Bootstrap/llvm-link -- --check \
       --extern Diagnostics=Diagnostics/src/api.co --extern Frontend=Frontend/src/api.co \
       --extern Backend=Backend/src/api.co Frontend/src/main.co

Shuttle runs the executable in ``Bootstrap/``. To read a file elsewhere,
pass an absolute path or a path relative to that directory. For example,
``shuttle run Bootstrap --cc Bootstrap/llvm-link -- ../Tests/Compiler/Driver/Inputs/println.co``
ends the table with ``Count: 27``.

The `driver <Frontend/src/main.co>`_ accepts a path or ``--src PATH`` in
each mode. These four commands return zero on success. An error writes
a diagnostic to standard error and returns one. The driver only prints
a table or tree once the requested stage succeeds.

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
`import loader <Frontend/src/semantic/imports.co>`_ resolves project
modules from the entry file's directory. Pass ``--extern NAME=PATH`` for
each external module. The driver looks for the standard library under
``Stdlib/StandardLibrary/src`` in the working directory or its parent.
Use ``--stdlib DIR`` to select another library root containing ``std/``.

The `signature pass <Frontend/src/semantic/signatures.co>`_ resolves
types and checks overloads before the
`body checker <Frontend/src/semantic/bodies.co>`_ checks initializers,
local bindings, expressions and control flow. The
`checked program <Frontend/src/semantic/checked_program.co>`_ retains
declaration signatures, expression results and the selected overload
and parameter mapping for each resolved call. It also records whether
a loop can exit and whether its body can reach the next iteration.

This is an initial semantic pass. Generic specialization, custom operators,
state dispatch, constant evaluation and lifetime checks still differ from
the native compiler. Identifier lookup recognizes canonically equivalent
Unicode spellings, but module paths must match the spelling on disk.
The bootstrap can reject valid programs and miss errors such as expanding
recursive generic calls. Use the native compiler for a complete build.

Emit a program
--------------

Build the bootstrap once, then use the path Shuttle prints. The following
commands compile `a two-argument call <../Tests/Backend/Inputs/bootstrap_add.co>`_
and link the resulting object. The program returns 42.

.. code-block:: sh

   bootstrap=$(shuttle build --manifest-path Bootstrap --cc Bootstrap/llvm-link)
   source_file=Tests/Backend/Inputs/bootstrap_add.co
   "$bootstrap" --src "$source_file" --emit llvm-ir -o Bootstrap/build/add.ll
   "$bootstrap" --src "$source_file" --emit-object Bootstrap/build/add.o
   cc Bootstrap/build/add.o -o Bootstrap/build/add
   Bootstrap/build/add

``--emit`` accepts ``llvm-ir``, ``assembly`` and ``object``. Without ``-o`` or
``--output``, the output replaces the source extension with ``.ll``, ``.s``
or ``.o``. An output request implies ``--kind executable``. Use
``--kind executable`` alone to check the entry point without writing
a file. The default triple comes from LLVM. Pass
``--target "$(cloth --print-target)"`` to match the native compiler's
toolchain when it differs. On x86, ``--target-bits 32`` or
``--target-bits 64`` selects the pointer width.

The `program lowering pass <Backend/src/program_lowering.co>`_ starts
with the checked entry point. It declares each reachable function once
and queues its body. Calls use the overload and parameter order selected
by the checker. The `function pass <Backend/src/lowering/function.co>`_
tracks bindings by declaration, so an inner binding can shadow an outer
one. Immutable scalars and ranges use their LLVM values directly.
Mutable bindings and array storage use slots in the function's entry block.

The `scalar pass <Backend/src/lowering/scalars.co>`_ handles integers,
floating-point numbers, booleans and characters. It supports arithmetic,
remainder, powers, comparisons, bitwise operations, shifts, numeric casts,
compound assignments and postfix updates. Integer types expose ``::min``
and ``::max``. Booleans and characters support ``.toInt()``.

The `control-flow pass <Backend/src/lowering/control_flow.co>`_ handles
short-circuit ``&&`` and ``||``, conditional values, ``else if`` chains,
``while``, ``do`` … ``while``, ``break`` and ``continue``. A
`range loop <Backend/src/lowering/ranges.co>`_ takes an inline or stored
numeric range. With an explicit step, the endpoints can appear
in either order. For example, ``for (def i <- 8..0; i -= 2)`` visits
8, 6, 4 and 2. A ``continue`` still runs the step.

`Stored ranges <Backend/src/lowering/range_value.co>`_ have two numeric
endpoints and a byte-sized flag. For example, ``def r = 1..4`` excludes
4 until ``r.inclusive = true``. You can read and update ``r.start`` and
``r.end``, test membership with ``x : r`` or ``x is r``, compare ranges
for equality and pass them to and from functions.

The bootstrap supports one-dimensional arrays of non-nullable scalars
and numeric ranges. The `array storage pass <Backend/src/lowering/array_storage.co>`_
keeps ``def a = [1, 2]`` inline as ``int[2]``. Write ``int[] a = [1, 2]``
for a growable array. Both forms support ``::size``, checked indexing,
indexed updates, equality, iteration, arguments and return values.
The `array access pass <Backend/src/lowering/array_access.co>`_ also
handles ``reserve``, ``append``, ``insert``, ``removeAt`` and ``clear``
on growable arrays.

Array copies are independent. A `loop over an array <Backend/src/lowering/array_iteration.co>`_
visits the values present when iteration starts, even if the loop body
clears the source. The bootstrap releases owned buffers on scope exit,
including paths that return, break or continue.

For programs with growable arrays or runtime checks, link the target's
``libcloth_runtime.a`` after the object. Floating-point remainder and
power can also require ``-lm``. The
`primitive float test <../Tests/Compiler/Driver/Inputs/primitive-floats.co>`_
exercises rounding, comparisons and checked conversions. With
``runtime`` set to the archive path, the following program returns 42.

.. code-block:: sh

   "$bootstrap" --src Tests/Compiler/Driver/Inputs/primitive-floats.co \
       --emit-object Bootstrap/build/floats.o
   cc Bootstrap/build/floats.o "$runtime" -lm -o Bootstrap/build/floats
   Bootstrap/build/floats

The `array traversal test <../Tests/Compiler/Driver/Inputs/growable-array-traversal.co>`_
clears its source array in the loop and still returns the sum of the
three original elements, 42.

.. code-block:: sh

   "$bootstrap" --src Tests/Compiler/Driver/Inputs/growable-array-traversal.co \
       --emit-object Bootstrap/build/traversal.o
   cc Bootstrap/build/traversal.o "$runtime" -o Bootstrap/build/traversal
   Bootstrap/build/traversal

Use a parameterless ``main`` and direct calls with all arguments supplied.
Reachable unsupported constructs, including strings, nested arrays,
nullable elements and user-defined structs, produce a diagnostic. Library emission,
``--extern`` calls and command-line arguments to ``main`` still require
the native compiler.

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

Compare token output
--------------------

A plain path prints each lexeme, token type and source span, followed by
a count that includes the end-of-file token.

For comparison with the `native lexer modes <../Documentation/compiler/Flags.rst#lexer-modes>`_,
use ``-L --src PATH`` to print the table or ``-l --src PATH`` to scan silently.
These explicit modes preserve the native success codes ``0xD00002`` and
``0xD00001`` respectively. Unix shells see 2 and 1.

Build the LLVM backend
----------------------

The `Backend library <Backend/src/api.co>`_ uses the LLVM C API. To build
just the library and its dependencies, run the following command from
the repository root.

.. code-block:: sh

   shuttle build backend --manifest-path Bootstrap

Shuttle prints the path to ``backend.o``. The
`Frontend API <Frontend/src/api.co>`_ exposes the checked program and
syntax types to Backend. The driver owns the program and keeps all
source units alive until lowering finishes. The
`backend test <../Tests/Backend/bootstrap-llvm.test>`_ shows how to
compile a separate consumer and link Diagnostics, the Cloth runtime
and LLVM.

Create a `LoweredModule <Backend/src/lowered_module.co>`_ with the
triple from ``cloth --print-target`` and the pointer width used for
checking. The module checks LLVM's data layout, owns the context,
target machine and builder, and verifies the IR before emitting LLVM IR,
assembly or an object file. Keep all type, function and value references
within their originating module's lifetime. Delete the module even if
initialization fails.

The `example consumer <../Tests/Backend/Inputs/bootstrap_llvm.co>`_
declares both functions before building their bodies. It uses scalar
parameters, local slots, integer constants, addition, calls and returns
to build the equivalent of `a small Cloth program
<../Tests/Backend/Inputs/bootstrap_add.co>`_. It constructs the functions
directly to exercise the LLVM bindings in isolation.

Run the tests
-------------

The `regression test <../Tests/Compiler/Driver/bootstrap-lexer.test>`_
compares the two lexers' output, diagnostics and exit status. It also
`checks syntax trees <../Tests/Compiler/Driver/Inputs/bootstrap_parser.py>`_,
parses the bootstrap sources and compares syntax errors with the native
compiler. The `semantic tests <../Tests/Compiler/Driver/Inputs/bootstrap_semantic.py>`_
check symbol output, imports and diagnostics, then run the checker on its
own frontend, backend and diagnostics. The
`lowering tests <../Tests/Compiler/Driver/Inputs/bootstrap_lowering.py>`_
compare LLVM IR with the native compiler for scalar operations, control
flow, stored ranges and arrays. They also compare selected object files
at each available x86 target width. The driver test links and executes
host objects, including programs that trigger runtime errors for division,
shifts, negative exponents, invalid casts, non-finite range endpoints,
stalled steps, out-of-bounds indices and array length mismatches.

The backend test compares all three output formats with the native
compiler, links the object and checks that the program returns 42.
It also checks target layouts and verifies that invalid IR leaves an
existing output file untouched. With the
`test dependencies <../Documentation/contributing/Testing.rst#test-dependencies>`_
installed, run both tests from the repository root.

.. code-block:: sh

   make test-file CASE=Tests/Compiler/Driver/bootstrap-lexer.test
   make test-file CASE=Tests/Backend/bootstrap-llvm.test
