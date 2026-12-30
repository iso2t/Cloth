.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Lowering bit slices
===================

`readBits <../../../Compiler/Backend/src/lowering/expressions/access.co>`_
uses the `checked slice <../frontend/BitSlices.rst>`_ to evaluate the base
once. If evaluation terminates, lowering stops there. Otherwise the value
supplies an ``iN`` bit pattern. Integers and software floats already have this
representation. Native floats use a same-width ``bitcast``.

For a K-bit slice starting at bit L, a logical right shift by L brings that
bit to position zero and ``trunc`` keeps K bits. Omit the shift when L is
zero. A full-width read needs neither operation. The `freestanding test
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-freestanding.co>`_
checks the instructions and links without the Cloth runtime.

Writing selected bits
---------------------

For a `single assignment <../../../Compiler/Backend/src/lowering/assignments/single.co>`_,
``destination`` captures the containing storage before the right side runs.
The `array access code
<../../../Compiler/Backend/src/lowering/arrays/place.co>`_ can refresh a
direct cell from its saved index if the buffer moved. For multiple
assignment, `receive <../../../Compiler/Backend/src/lowering/assignments/distribution.co>`_
saves the results first and then selects each destination in order.
Both paths call `storeBits <../../../Compiler/Backend/src/lowering/storage/stores.co>`_.

A partial write reads the current value at the refreshed address. It
zero-extends both the K-bit replacement and a K-bit all-ones mask to N bits,
then shifts both left by L. The result is ``(current & ~mask) | replacement``
using those shifted operands. This preserves any changes to other bits made by
the right side or an earlier destination.

A full-width write skips the load and merge. Lowering converts the bits back
to the storage type, restores nullable wrapping if needed and sends the
whole value through the usual store and mutation checks. See the `storage
tests <../../../Compiler/Tests/Frontend/Driver/bit-slicing-storage.co>`_.

Signaling NaNs on x86
---------------------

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
<../../language/operators/BitSlices.rst#reading-integer-and-floating-point-bits>`_
and the `round-trip tests
<../../../Compiler/Tests/Frontend/Driver/bit-slicing-writes.co>`_.

`Backend <index.rst>`__
