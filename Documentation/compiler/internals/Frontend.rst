.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

From source to a checked program
================================

An imported call such as ``identity(42)`` crosses two file scopes. The
frontend finds the public declaration, checks its signature and records
which parameter receives ``42``. The backend gets that decision along with
the syntax tree. The `two-file example
<../../../Tests/Compiler/Driver/Inputs/imported-calls/>`_ exercises the
handoff with a real object file.

Source and declarations
-----------------------

``SourceFile`` keeps the original UTF-8 text and path. The lexer keeps a
token's spelling and source span, alongside a normalized lookup key for
identifiers. Parsing builds a ``SourceUnit`` with header imports,
declarations, and the end-of-file span. Spans keep the source available
for diagnostics, including reports about an imported file. Use the
original token for a label and the lookup key for name comparisons.
See the `source unit <../../../Compiler/include/ast/source_unit.hpp>`_
and `diagnostic label conventions <../../../Diagnostics/README.rst>`_.

Declaration collection builds a ``SymbolTable`` for each file, including
the scopes of types and states. Overloads share a name and retain their
own signatures. The checker follows imports from the entry file. It reuses
a source by canonical path and, when a native module supplies generated
imports, by owning module. This lets two libraries share a source file
and resolve its generated imports independently. After resolving each
file's declarations and explicit imports, the checker adds each public
name from the selected library's ``std/prelude.co`` wherever the
file has no binding for it. See the
`prelude lookup rules <../../language/source/Namespaces.rst#standard-library-prelude>`_.
Resolving signatures across these scopes before checking bodies
allows a call to a later declaration and mutually recursive functions.
See `symbol collection <../../../Compiler/src/semantic/symbol_table.cpp>`_
and `import resolution <../../../Compiler/src/semantic/imports.cpp>`_.

Bodies, defaults, and instances
-------------------------------

The checker resolves names throughout a body, including code after an
unconditional transfer. It checks defaults in their declaration's
scope even when every caller supplies the argument explicitly. For
a call it records the chosen declaration and the mapping from actual
arguments to parameters. The mapping preserves the caller's written
evaluation order, including when named arguments appear out of order.

Generic declarations are checked against their bounds. A concrete
instance carries its substituted signature and body facts. The same
syntax node can have different types or call targets in different
instances. A separately declared state can likewise have different
member selections for each class that attaches it. Use the facts for the
instance or attachment being examined. For example, ``value::type``
in a generic function has one syntax node. Each instance records its
receiver type in its own ``BodyFacts::providers`` table. Lifetime analysis
and lowering read the selection from the body they are processing.
See `generic instance checking <../../../Compiler/src/semantic/instances.cpp>`_
and the `provider specialization test
<../../../Tests/Compiler/Semantic/Unit/generic_instances_test.cpp>`_.

The checked program
-------------------

``CheckedProgram`` owns the file symbol tables and the declarations they
reference. Its maps use syntax nodes and symbols as keys. Keep these
objects alive at stable addresses while reading the maps. The program
also carries the selected target layout, struct layouts, dispatch tables,
and the entry point when checking an executable.

``ExpressionInfo`` describes ordered results and whether evaluation
can fall through. A ``void`` call can continue with no value, while
``std::exit(7)`` has no continuing path. The checker records termination
from the intrinsic on the selected declaration. Body facts also record the target of
a loop jump, the operation chosen for a ``for``, and any receiver checks
needed after evaluating arguments or an assignment's right-hand side.
These distinctions determine which side effects can reach the next
operation. See the `checked program definitions
<../../../Compiler/include/semantic/checked_program.hpp>`_ and the
`body-checking tests <../../../Tests/Compiler/Semantic/Unit/checked_program_test.cpp>`_.

Library intrinsics
------------------

A library declaration can bind to a compiler operation using a body such
as ``= intrinsic "text.utf8.decode"``. Registration checks the component
path under the configured standard library root, the enclosing ``std``
namespace, and the declaration's kind and signature.
Copying the spelling into an application does not register a new intrinsic.
The `program boundary checks <../../../Compiler/src/semantic/program_boundaries.cpp>`_
also select the entry point for executable checking. For what the selected
program can emit, see `Lowering a checked program <Backend.rst>`_.

The checker loads ``std/numeric.co`` and ``std/primitive.co``
independently when they exist under the selected standard-library root. The
first module supplies members for integer and floating-point receivers.
The second binds ``primitive.string``, ``primitive.char``, and ``primitive.bool``.
Member lookup binds each declaration's implicit ``self`` type parameter
to the receiver's resolved type. The generic instance key carries that type
through body checking and native code generation. The checker diagnoses
invalid constant arguments at the call site for matching library overloads.
A primitive method or formatter is available only when its backing declaration
supplies that member. See the
`numeric declarations <../../../Stdlib/StandardLibrary/src/std/numeric.co>`_
and `text and boolean declarations <../../../Stdlib/StandardLibrary/src/std/primitive.co>`_.

Numeric range expressions use the public ``std::Range<T>`` struct from the
configured `range module <../../../Stdlib/StandardLibrary/src/std/range.co>`_.
The checker recognizes that declaration by identity for range membership
and iteration. It verifies the types and order of the fields that native
range operations read.

``using std::console;`` loads
`std/console.co <../../../Stdlib/StandardLibrary/src/std/console.co>`_.
Calls to the imported functions use ordinary lexical lookup. The checker diagnoses an
unprintable argument at the call site and specializes the generic body
with the inferred payload type. The console module binds its two I/O
intrinsics to the runtime's UTF-8 write and prompted line-read operations.
