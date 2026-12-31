.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Thread boundaries
=================

Cloth's ownership rules assume that one designated thread executes
Cloth code. The language currently has no operations for creating
threads, synchronizing shared memory or accessing atomic values.
``std::move`` transfers ownership within that execution. A ``final``
binding or read-only alias alone cannot make shared access safe.

Native C code can run workers on data that C owns. Before giving a worker
bytes from Cloth, copy them into C-owned storage. Manage the copy's lifetime
and synchronization in C.

Keep Cloth owners, visitors, references, pointers, array storage addresses
and callbacks into Cloth on the designated thread. Concurrent entry into
Cloth and shared access to Cloth-owned storage are outside Cloth's safety
guarantee. See the `native interop safety boundary
<../interop/Safety.rst>`_.

Native interop
--------------

These ownership and visitor checks apply to Cloth code. Native bindings
can pass scalars and read-only byte snapshots to C or assembly, subject to a trusted
native contract for bounds, access and lifetime. See the `native interop
safety boundary <../interop/Safety.rst>`_
before writing or importing a native binding.

`Ownership <index.rst>`__
