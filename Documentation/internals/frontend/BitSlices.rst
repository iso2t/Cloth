.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Checking bit slices
===================

In ``words[i][7..4]``, the parser builds two ``IndexExpression`` nodes.
The outer selector is a ``BinaryExpression`` with operator ``..`` and a
source span for each endpoint. See the
`bit slice parse tree <../../../Compiler/Tests/Frontend/Parser/bit-slicing.co>`_.
The `subscript checker <../../../Compiler/Frontend/src/semantic/expressions/access.co>`_
resolves the base first. The inner access checks an array index. The
outer access selects bits because the element is a number. An overloaded
indexer still receives an ordinary range.

`checkBitSlice <../../../Compiler/Frontend/src/semantic/operators/bit_slices.co>`_
checks each endpoint independently. It calls ``evaluateConstant`` without
using facts about mutable locals. It compares the integer digits with
the width limit before narrowing to a host index. The endpoints can
have different integer types. No ``Range<T>`` is needed. An invalid
endpoint, reversed pair or ``..=`` selector gives ``C3039``. See the
`diagnostic spans <../../../Compiler/Tests/Diagnostics/bit-slicing.test>`_.

The checked slice
-----------------

The checker records a `BitSlice
<../../../Compiler/Frontend/src/semantic/checked/operators.co>`_ for the current
body and node. It holds the base node, effective source width, low bit
and result width.
The result type is ``unsigned int<K>``, where ``K = hi - lo + 1``. An open
numeric generic has ``sourceWidth`` zero. Each concrete instance checks the
indices again against its own width. The
`bit slice evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/access.co>`_
uses the same record to extract bits from the integer representation
or the saved floating-point encoding.

Writing a slice
---------------

For a write, the `assignment checker
<../../../Compiler/Frontend/src/semantic/statements/assignments.co>`_ uses the slice
width to type a literal and checks the base for writable storage.
The slice itself has no address. After checking the right side,
``sliceCandidate`` reconstructs the whole number when enough bits are
known. A partial write can use only facts still valid at that point.
A known violation of a binding constraint gives ``C3144``. Otherwise
the ordinary store checks still apply. See the
`bit slice cases <../../../Compiler/Tests/Frontend/Semantic/bit-slicing-cases.test>`_
and `Lowering bit slices <../backend/BitSlices.rst>`_.

`Frontend <index.rst>`__
