.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Decimal conversion and integer formatting
=========================================

The `decimal converter <../../../Compiler/Runtime/src/float.c>`_ uses three
stack buffers for powers of five, products and quotients. Each call owns its
buffers, so a nested conversion preserves the outer digits.

Precision determines the size of each buffer, up to 16,384 32-bit words (64
KiB). The converter stores the input, rounding bounds and decimal digits
separately. Public integer operations retain their 4,096-word limit.

For long literals the parser rounds both ends of the interval represented
by a prefix. If the results disagree, it reads more digits. The parser
accounts for any nonzero suffix when an endpoint falls exactly halfway
between two values. The converter reports an error if a result needs
more precision than the bounded workspace can supply.

Shortest representations
------------------------

The `text formatter <../../../Compiler/Runtime/src/text.c>`_ borrows digits
while the converter is active and writes the final string in one allocation.
For a very large integer expansion the binary words and decimal digits share
that allocation. The conversion consumes words from the front and writes
digits from the back.

The C function ``clothFloatDecimal`` still returns independently owned
digits for callers that need to keep them. The `decimal allocation test
<../../../Compiler/Tests/Frontend/Driver/decimal-scratch.test>`_ counts
allocations from the first call and round-trips the largest finite
65,536-bit value.

Integer formatting
------------------

The `integer formatter <../../../Compiler/Runtime/src/text.c>`_ shares one
conversion path across ``::str``, ``toStringRadix`` and integer fields in
``std::format``. Each call copies the magnitude into a stack buffer sized from
the integer width and radix.

For bases 2, 4, 8, 16 and 32, the significant bit count gives the exact
digit count. The formatter writes those digits directly into the result. For
other bases the quotient shrinks at the front of the buffer as digits fill
it from the back.

At 65,536 bits the scratch buffer takes 8 KiB for power-of-two bases,
21,846 bytes for decimal and at most 64 KiB for any supported radix.
Signs, prefixes and padding go directly into the returned string, so
field width and precision do not increase stack usage. The
`integer allocation test
<../../../Compiler/Tests/Frontend/Driver/integer-scratch.test>`_ checks
one allocation per nonempty result and none for an empty field. It runs
both the 19-digit and 9-digit decimal paths on hosts with 128-bit integers.

`Backend <index.rst>`__
