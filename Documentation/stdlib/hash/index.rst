.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Hashing and checksums
=====================

Import ``std::hash``. Both ``fnv1a64`` and ``md5`` accept either a
``string`` or an ``unsigned int<8>[]``. The string overload processes the
UTF-8 bytes, including any embedded zeros.

``fnv1a64(data)``
   Return the 64-bit FNV-1a hash as an ``int<64>``. The sign reflects
   the high bit of the result.
``md5(data)``
   Return the 16 bytes of the legacy MD5 checksum as
   ``unsigned int<8>[16]``. For ``"abc"`` they are
   ``900150983cd24fb0d6963f7d28e17f72`` in hexadecimal.
``mix64(int<64>& z)`` and ``mix64(int<64>* z)``
   Mix a mutable integer in place. The seed retains the result of
   the second multiplication. The returned ``int<64>`` includes the
   final XOR. Both ``std::mix64(seed)`` and ``std::mix64(&seed)`` modify
   the caller's binding.

.. code-block:: text

   using std::hash;
   using std::strings;

   fn<bool> sameBytes(string text) =
       std::fnv1a64(text) == std::fnv1a64(std::encodeUtf8(text));

`Standard library <../index.rst>`__
