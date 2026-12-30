.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Integer storage layout
======================

The width of an integer determines how many bits it can represent. Its
storage size also includes padding for alignment. Signed and unsigned
integers of the same width have the same layout, from 1 through 65,536 bits.

Round the width up to whole bytes, then round the byte count up to a multiple
of the target's integer alignment. This gives the scalar's ``::size`` and the
distance between consecutive array elements. On the array itself, ``::size``
counts elements.

On Windows and Linux x86 targets, widths up to 8, 16 and 32 bits align to 1,
2 and 4 bytes respectively. Widths from 33 through 64 bits align to 8 bytes,
except on 32-bit x86 System V where they align to 4. Wider integers align to
16 bytes.

Three ``int<12>`` elements occupy six bytes at offsets 0, 2 and 4. For
``int<65536>``, the first two elements start at byte offsets 0 and 8,192.

For the offsets of integer fields within a struct, see `Aggregate
storage layout <Aggregates.rst#struct-fields>`_.

The compiler calculates integer alignment, array stride, and struct field
positions in the `storage layout implementation
<../../../Compiler/Backend/src/lowered_module.co>`_.

`Storage layout <index.rst>`__
