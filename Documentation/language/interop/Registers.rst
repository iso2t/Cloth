.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Inline assembly
===============

Use a statement inside a function or method when Cloth should manage
the surrounding control flow. The closing brace ends the statement.
Omit the binding list if no general-purpose registers are involved.

.. code-block:: text

   fn spinWait() {
       interop<ASM, x86_64> { pause }
   }

Moving values
-------------

Write the register on the left and the Cloth expression or destination
on the right. These x86 examples use Intel syntax.

===================  ===================================================
Binding              Effect
===================  ===================================================
``eax <- value``     Place the input in ``eax`` before the block.
``eax -> value``     Assign the final contents of ``eax`` to ``value``.
``eax <-> value``    Supply the old value and assign the result back.
``eax -> _``         Allow the block to overwrite ``eax`` and discard it.
===================  ===================================================

For example, ``mul ecx`` multiplies the unsigned values in ``eax`` and
``ecx``. The low half replaces ``eax`` and the high half goes into ``edx``.

.. code-block:: text

   fn<unsigned int<32>, unsigned int<32>> multiplyWide(
       unsigned int<32> a, unsigned int<32> b
   ) {
       unsigned int<32> high = 0;
       interop<ASM>(eax <-> a, ecx <- b, edx -> high) {
           mul ecx
       }
       return a, high;
   }

Calling ``multiplyWide(0xFFFFFFFF, 2)`` returns ``0xFFFFFFFE`` and ``1``.
If you need only the low half, use ``edx -> _`` and return ``a``. Declaring
the clobber tells the compiler to protect live values in that register.
An input-only register must retain its input when the block finishes.

Cloth evaluates inputs once in list order, loads the registers, executes
the instructions and captures all outputs. It then assigns the captured
values in list order. Each destination must be a distinct mutable local
or parameter. Ordinary assignment checks, including `numeric constraints
<../guards/Constraints.rst>`__, apply. Use a temporary for an array
element or object field.

Register widths
---------------

The signed or unsigned integer must have the register's exact width.
The transfer preserves its bits. For example, ``al``, ``ax``, ``eax`` and
``rax`` take 8, 16, 32 and 64 bits. A target-sized integer matches a
register of pointer width. To narrow a wider input, write an explicit
conversion such as ``eax <- (wide -> unsigned int<32>)``.

* On x86 use the general-purpose registers based on ``ax``, ``bx``,
  ``cx``, ``dx``, ``si`` and ``di``. The low bytes ``sil`` and ``dil``,
  the 64-bit forms and ``r8`` through ``r15`` require x86-64. High-byte
  registers such as ``ah`` and stack and frame pointers are unavailable.
* On AArch64 use ``w0`` through ``w28`` or ``x0`` through ``x28``,
  excluding the platform register ``w18`` and ``x18``.
* Use lower-case register names without a percent sign in the list,
  including with AT&T instructions. Floating-point and vector register
  bindings are unsupported.

Use each register family once, including clobbers. For example, writing
``eax`` also clears the upper half of ``rax``, so binding both is an error.

Flags and memory
----------------

By default the block may change condition flags and read or write
memory. Explicit ``flags -> _`` and ``memory -> _`` have the same effect.
If you can guarantee preservation, say so separately for each resource.

.. code-block:: text

   fn<unsigned int<32>> byteSwap(unsigned int<32> value) {
       interop<ASM>(eax <-> value, flags <- _, memory <- _) {
           bswap eax
       }
       return value;
   }

Here ``flags <- _`` promises that condition flags are unchanged.
``memory <- _`` permits reads and promises no writes. The compiler may
use these guarantees during optimization. Only these two resources
accept ``<- _``. Each takes a single direction and the discard marker.

Every inline block is volatile. Even if the result of ``byteSwap`` goes
unused, the instruction still runs. A memory clobber describes effects
to the compiler. Hardware fences and atomic synchronization require
appropriate instructions.

Keep branches inside the block and fall through to the next Cloth
statement. Define a numeric label with ``1:`` and branch to the nearest
previous definition with ``1b`` or the next one with ``1f``. Follow the `stack and control-flow rules <Safety.rst>`__.

`Interop <index.rst>`__
