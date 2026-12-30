.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Passing a read-only byte buffer
===============================

One Cloth argument of type ``final unsigned int<8>[]`` supplies two C
arguments, a pointer to the bytes and a count. Suppose ``bytes.h`` declares
this function.

.. code-block:: c

   unsigned int meter_checksum(const unsigned char *data, size_t length, unsigned int seed);

.. code-block:: text

   interop<C> {
       #include "bytes.h"
   }
   fn<unsigned int<32>> checksum(final unsigned int<8>[] data, unsigned int<32> seed) = interop<C>("meter_checksum");

   pub fn<int> main() {
       unsigned int<8>[] data = [0, 255, 7];
       return if (checksum(data, 2) == 826) 42 else 1;
   }

The call ``checksum(data, 2)`` passes a pointer to the three bytes, the
length 3 and the seed 2. Even the leading zero counts. The `C implementation
<../../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes.c>`__
multiplies the running checksum by three and adds each byte. Starting at 2
gives 6, then 273, then 826.

An empty array passes ``(NULL, 0)`` even if it has reserved capacity. Clang
checks the pointer and count types and flags a declared non-null requirement
on a named binding. The C code must accept the empty case, read within the
supplied length and use the address only until it returns.

When Cloth copies the bytes
---------------------------

Cloth evaluates arguments once in written order. As it reaches each array
argument, it saves an independent snapshot of the contents and length. A
later argument can overwrite cells, reserve space, clear the array or
replace it. C still sees the earlier contents and length.

Passing the same array twice takes a snapshot at each argument position. A
fixed byte array can also supply this parameter through the usual array
conversion. See the `executable checksum and argument-order example
<../../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes.co>`_ and its
`C reference caller
<../../../Compiler/Tests/Frontend/Driver/Inputs/c-interop/bytes-reference.c>`_.

When C requires a non-null pointer
----------------------------------

In a braced C body, the parameter has two read-only fields, ``data`` and
``size``. If a synchronous API requires a valid address even for zero bytes,
supply a placeholder address in the empty case.

.. code-block:: text

   fn<unsigned int<32>> checksumNonNull(final unsigned int<8>[] bytes) = interop<C> {
       static const unsigned char empty = 0;
       return vendor_checksum(bytes.size ? bytes.data : &empty, bytes.size);
   };

The C function must respect the `lifetime of the buffer <Safety.rst>`_.

`Interop <index.rst>`__
