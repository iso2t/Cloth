.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Types and the target
====================

``LoweredModule`` creates an LLVM target machine using the toolchain's
triple. The `target machine <../../../Compiler/Backend/src/llvm/target_machine.co>`_
initializes the host assembler. For an explicit non-native target it can
also register the x86 or AArch64 backend if the LLVM SDK supplies it.
The backend reads LLVM's target, assembly parser and assembly printer
lists separately. An SDK can include a parser without a matching printer.
On x86 the requested width selects the architecture while retaining
the platform and ABI. Before lowering the entry point, the backend sets
the module's triple and data layout and checks LLVM's pointer width and
integer allocation and alignment with `checkLayout
<../../../Compiler/Backend/src/llvm/target.co>`_.
Target-dependent widths such as ``usize`` must agree at both ends of the
`frontend handoff <../frontend/Program.rst>`_.

`TypeLayouts <../../../Compiler/Backend/src/program/types.co>`_ keeps the
value type, storage type and shape witness positions together for each
struct specialization. Internal direct calls pass local values. A fixed-size
array travels as a snapshot of its cells.

The storage type of a struct determines field offsets. A nullable scalar
carries its presence information so a present zero survives storage and a
call. A fixed-size array local stores its elements at the checked stride.
See `LLVM value types <../../../Compiler/Backend/src/value_types.co>`_,
`integer layout <../../compiler/storage/Integers.rst>`_, and `aggregate
layout <../../compiler/storage/Aggregates.rst>`_.

Floating-point layouts and operations
-------------------------------------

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

Custom-width arithmetic
-----------------------

`Custom float lowering
<../../../Compiler/Backend/src/lowering/numerics/software_float.co>`_ passes
the address of each operand and its width to the runtime. A conversion also
supplies both numeric kinds. For example, ``int<14>`` and ``float<14>`` both
use ``i14``, but converting the integer 1 requires encoding a floating-point
exponent.

The runtime keeps a separate binary scale and integer significand. Addition
can discard an operand too small to affect rounding before aligning the
significands. Division keeps an extra quotient bit and tests the remainder to
identify exact ties. See the `format checks
<../../../Compiler/Tests/Frontend/Driver/Inputs/float-formats.c>`_ and
`maximum-width example
<../../../Compiler/Tests/Frontend/Driver/maximum-float.co>`_.

Custom-width arithmetic, comparisons and numeric casts use stack buffers
sized from the operand and result widths. Addition aligns one operand in
place and reuses its buffer for the sum. Division writes the quotient over
the dividend. Remainder reuses the same three buffers for every modular
product, so a large exponent gap does not increase scratch space.

Each call owns its buffers, including calls nested inside exponentiation. At
65,536 bits the largest operations use about 80 KiB of scratch arrays, in
addition to the caller's storage.

The `allocation test <../../../Compiler/Tests/Frontend/Driver/float-scratch.co>`_
rejects heap allocations in the arithmetic helpers from the first call.

Variant layout
--------------

The `variant layout builder
<../../../Compiler/Backend/src/program/variants.co>`__ asks the target for
the size and alignment of each nonempty case record. It takes the two
maxima independently. An internal 32-bit tag precedes a zero-length
array of the most aligned record type and a byte array as large as the
largest record. The zero-length array aligns the bytes without storing
another payload. Tag zero denotes cleared storage. Source cases start
at one.

Stored variants and function results share the same layout, including
inline fixed arrays. The `default expression
<../../../Compiler/Backend/src/lowering/expressions/defaults.co>`__
builds the selected record and writes its tag. The
`generated comparison
<../../../Compiler/Backend/src/lowering/variants/equality.co>`__
checks the tags before loading matching payloads as records. This
representation is private to the compilation.
The `storage tests <../../../Compiler/Tests/Frontend/Driver/variants-storage.co>`__
exercise arrays, class fields, strings and wide integers.

`Backend <index.rst>`__
