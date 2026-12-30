.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Types and signatures
====================

`ResolvedType <../../../Compiler/Frontend/src/semantic/types/resolved_type.co>`_
pairs a compact spelling with the symbol that declares a nominal type.
Builtins have symbol zero. `sameType
<../../../Compiler/Frontend/src/semantic/types/compatibility.co>`_ compares
the spellings. When both types carry a symbol, the symbols must also match.

`resolveType <../../../Compiler/Frontend/src/semantic/types/resolution.co>`_
resolves each written type argument in the caller's scope. The
`parameter checker <../../../Compiler/Frontend/src/semantic/types/parameters.co>`_
uses the declaration to count required and defaulted parameters.
The `primitive type checker
<../../../Compiler/Frontend/src/semantic/types/primitives.co>`_ validates
numeric widths and normalizes ``int<32>`` and ``float<32>`` to ``int`` and
``float``. See the `maximum width test
<../../../Compiler/Tests/Frontend/Driver/maximum-float.co>`_.

The `array helpers <../../../Compiler/Frontend/src/semantic/types/arrays.co>`_
read dimensions from the outside in. In ``int[3]?[2]``, the outer array
has three rows. Calling ``element()`` gives ``int[2]?``, so the row can
be absent. Calling ``withOuterArray(3)`` on that row type restores the
original spelling. See the `nullable array row tests
<../../../Compiler/Tests/Frontend/Driver/nullable-array-rows.test>`_.

Resolving signatures
--------------------

The `signature pass <../../../Compiler/Frontend/src/semantic/signatures.co>`_
`builds a signature
<../../../Compiler/Frontend/src/semantic/signatures/declaration.co>`_
for each symbol and stores it in a ``DeclarationInfo`` record.
It collects `parameters and results
<../../../Compiler/Frontend/src/semantic/signatures/callables.co>`_,
`parent types <../../../Compiler/Frontend/src/semantic/signatures/parents.co>`_
and `type parameters
<../../../Compiler/Frontend/src/semantic/signatures/type_parameters.co>`_
in declaration order. In the `constructor bound tests
<../../../Compiler/Tests/Frontend/Semantic/checked-program-cases.test>`_,
the bound in ``construct<T: new(int value)>`` adds a function symbol for
the constructor. The pass keeps reading the symbol table as it grows
so that this function gets its own signature.

Operators and inherited declarations
------------------------------------

For an operator, `OperatorForm
<../../../Compiler/Frontend/src/semantic/signatures/operators.co>`_
records the spelling, type selector, operand count, provider syntax and
receiver position. The checker uses these facts to validate the operands
and determine the result. It leaves an inferred result as ``auto`` until
the body pass checks the expression.

Once all signatures are available, the checker can resolve array lengths
that depend on later constants. It verifies the `standard library Range layout
<../../../Compiler/Frontend/src/semantic/signatures/library_layouts.co>`_
before checking `applied types
<../../../Compiler/Frontend/src/semantic/signatures/applied_types.co>`_
and `overload declarations
<../../../Compiler/Frontend/src/semantic/signatures/overloads.co>`_.
In the `index validator test
<../../../Compiler/Tests/Frontend/Semantic/index-validator.co>`_,
``Slots`` declares an index setter with a ``usize`` index. The checker reports
``C3093`` because the same type must declare a matching ``[]?`` validator.

`Frontend <index.rst>`__
