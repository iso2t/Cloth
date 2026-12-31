.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Assembly functions
==================

A function can supply its own instructions or name a symbol defined in
assembly. Callers use an ordinary Cloth declaration. To put instructions
inside a Cloth function or method, use `inline assembly <Registers.rst>`__.

Writing a function
------------------

This program adds two integers on x86-64 System V and exits with 42.

.. code-block:: text

   fn<int<32>> add(int<32> a, int<32> b) = interop<ASM, x86_64> {
       mov eax, edi
       add eax, esi
       ret
   };

   pub fn<int> main() = add(20, 22);

Cloth supplies the function symbol, section, alignment and linkage. The
first instruction at the assembly entry point is ``mov eax, edi``. Supply
any prologue, stack adjustment, register saves, restores and return
instruction yourself. End the declaration with ``};``. Use ``pub`` and
namespaces as for an ordinary Cloth function.

The native entry point follows the target C calling convention.
For the two 32-bit arguments and result above, use these registers.

=================  ==============  ===============  ======
Target             First argument  Second argument  Result
=================  ==============  ===============  ======
x86-64 System V    ``edi``         ``esi``          ``eax``
x86-64 Windows     ``ecx``         ``edx``          ``eax``
AArch64            ``w0``          ``w1``           ``w0``
=================  ==============  ===============  ======

On AArch64 the same function needs only two instructions.

.. code-block:: text

   fn<int> add(int a, int b) = interop<ASM, AArch64> {
       add w0, w0, w1
       ret
   };

A binding needs a concrete file or namespace function with required
parameters and at most one result. Use the `C scalar types <CallingC.rst>`__
or return ``void``. A ``final unsigned int<8>[]`` parameter passes a
`read-only snapshot <Buffers.rst>`__ as two native arguments, a data
pointer and a target-sized byte count. For a sole buffer argument on
x86-64 System V, ``rdi`` holds the pointer and ``rsi`` holds the count.
An empty snapshot passes a null pointer and zero. Check the count before
reading. Never retain the pointer after returning.

Binding a symbol
----------------

Use a preamble to control symbol spelling, visibility, sections, data
and alignment. Here the assembly defines ``asm_double`` and the Cloth
declaration gives it the name ``twice``.

.. code-block:: text

   interop<ASM, x86_64, ATT> {
       .text
       .globl asm_double
   asm_double:
       movl %edi, %eax
       addl %eax, %eax
       ret
   }

   fn<int> twice(int value) = interop<ASM>("asm_double");
   pub fn<int> main() = twice(21);

The name in quotes is the assembler symbol, including any platform
prefix. If a separate object or library defines it, omit the preamble
and `link that object <../../compiler/driver/Assembly.rst>`__. You must
ensure that the declared signature matches the actual implementation.

Selecting syntax
----------------

``interop<ASM>`` uses the compilation target. On x86 the default dialect is
Intel. To select a dialect, write the architecture first, as in
``interop<ASM, x86_64, Intel>`` or ``interop<ASM, x86_64, ATT>``. Use
``x86`` for 32-bit x86. AArch64 uses its native syntax and takes no
dialect selector. The same choices apply to inline blocks.

A selector requires a matching target. A mismatch is an error even in
an unused function. Choose the source files for a target before compiling.
Keep section changes and assembler directives balanced and use
position-independent addressing where the target requires it.

Read the `native safety requirements <Safety.rst>`__ before running
assembly in an application, kernel or firmware.

`Interop <index.rst>`__
