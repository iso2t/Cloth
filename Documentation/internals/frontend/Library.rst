.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Library intrinsics
==================

A declaration such as ``= intrinsic "text.utf8.decode"`` binds a library
function to a compiler operation. The checker verifies the component path
under the configured standard library root, the enclosing ``std`` namespace
and the declaration's kind and signature. Copying the spelling into an
application cannot register a new intrinsic. See `Lowering a checked program
<../backend/index.rst>`_ for the operations the backend emits.

Checking result propagation
---------------------------

The `results component <../../../Compiler/Stdlib/StandardLibrary/src/std/results.co>`_
re-exports ``Result`` and ``Unit`` and binds ``results.try``. The file
component imports just the `value declarations
<../../../Compiler/Stdlib/StandardLibrary/src/std/results/types.co>`_.
The `source reader <Source.rst>`_ imports ``std::results`` as well to
propagate read failures with ``std::try``.
The checker validates the public generic function and both variant cases.
A user declaration named ``try`` has ordinary call semantics.

After overload selection the `propagation checker
<../../../Compiler/Frontend/src/semantic/expressions/calls/propagation.co>`_
compares the resolved error type with the current callable's error type.
It records the operand and both variant types for the checked body and
call site. Each generic instantiation can have different layouts.
Only the successful path continues. An operand that already exits
still has no continuation.

Binding primitive methods
-------------------------

The checker loads ``std/numeric.co`` and ``std/primitive.co``
independently when they exist under the selected standard-library root. The
first module supplies members for integer and floating-point receivers.
The second binds ``primitive.string``, ``primitive.char``, and ``primitive.bool``.
Member lookup binds each declaration's implicit ``self`` type parameter
to the receiver's resolved type. The generic instance key carries that type
through body checking and native code generation. A primitive method or
formatter is available only when its backing declaration supplies that
member. See the
`numeric declarations <../../../Compiler/Stdlib/StandardLibrary/src/std/numeric.co>`_
and `text and boolean declarations <../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_.

Each ``CheckedProgram`` owns one `method handler per primitive family
<../../../Compiler/Frontend/src/semantic/primitives/primitive_methods.co>`_. The
`numeric handlers <../../../Compiler/Frontend/src/semantic/primitives/numeric_methods.co>`_
share the signatures of ``abs``, ``signum`` and ``clamp`` across widths.
``IntegerMethods`` and ``FloatMethods`` override ``check`` to diagnose invalid
constant operands at the call site. The `text and boolean handlers
<../../../Compiler/Frontend/src/semantic/primitives/text_methods.co>`_ describe their
signatures, including both separator types for ``split``.

When a library adds an overload with a different signature, the checker
resolves the call before applying any primitive method checks.
For example, the `numeric method test
<../../../Compiler/Tests/Frontend/Driver/numeric-methods.test>`_ adds
``toStringRadix(string text)``. That overload accepts ``text = "ok"``,
while ``toStringRadix(int radix)`` requires a positional argument and
rejects the constant ``36 + 1``.

Ranges and console functions
----------------------------

Numeric range expressions use the public ``std::Range<T>`` struct from the
configured `range module <../../../Compiler/Stdlib/StandardLibrary/src/std/range.co>`_.
The checker recognizes that declaration by identity for range membership
and iteration. It verifies the types and order of the fields that native
range operations read.

``using std::console;`` loads
`std/console.co <../../../Compiler/Stdlib/StandardLibrary/src/std/console.co>`_.
Calls to the imported functions use ordinary lexical lookup. The checker diagnoses an
unprintable argument at the call site and specializes the generic body
with the inferred payload type. The console module binds its I/O
intrinsics to the runtime's UTF-8 writes and prompted line reads.

Format patterns
---------------

The `format checker
<../../../Compiler/Frontend/src/semantic/expressions/format.co>`_ recognizes
the library's ``format`` declaration and its private renderer together. For
mixed fields and inferred primitive arguments, a ``FormatCall`` holds the
operands in source order, the pattern's position and the specialized
renderers. A stored array uses a single renderer for all elements.

The checker validates constant patterns and known lengths. The `backend
writer <../backend/Text.rst>`_ checks the pattern and length at runtime
before rendering. Explicit type arguments and homogeneous aggregate values
follow the ordinary variadic rules for conversion and ownership.

`Frontend <index.rst>`__
