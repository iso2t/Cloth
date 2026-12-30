.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Storage layout
==============

The target determines the size and alignment of values in memory.
For example, an array's stride includes any padding needed to align
the next element. Use `--target-bits <../Flags.rst#target-width>`__
to select the pointer width.

* `Integer sizes and alignment <Integers.rst>`__
* `Struct fields, nullable values and arrays <Aggregates.rst>`__

`Compiler manual <../index.rst>`__
