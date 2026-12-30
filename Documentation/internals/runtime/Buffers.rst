.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Native buffers in compiler modules
==================================

A compiler module that needs temporary native storage can use
``NativeBuffer``. Add ``uses "Support"`` to the manifest and
``using Support: NativeBuffer;`` to the source file.

A call to ``reserve(count, width)`` returns the address of uninitialized
storage. A zero result means the request was empty, the size overflowed or
allocation failed. Finish using the bytes before the next reservation, which
can move the allocation.

To let a native helper grow the buffer, pass the borrowed handle returned by
``handle()``. The ``NativeBuffer`` object creates and releases the
descriptor through bindings private to Support. The `standalone buffer test
<../../../Compiler/Tests/Frontend/Driver/native-buffer.co>`_ shows how to
build a client and link it with Support.

`Runtime <index.rst>`__
