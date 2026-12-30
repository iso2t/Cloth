.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Thread confinement
==================

Generated code assumes that one designated thread executes Cloth. The object
registry lock protects slot metadata. The function ``clothRtObjectData``
releases that lock before the generated load or store. The array-borrow lock
also protects generations only during the check.

Another thread could free the storage between the check and its use or race
with a field or element write. A ``final`` binding can still refer to
mutable nested storage. Neither lock makes concurrent access through a
visitor safe.

Keep validation and the entire read or write on the same thread. Array
growth and destruction can invalidate a previous visit. Before handing
data to a native worker thread, copy it to storage that the worker owns.
See `thread boundaries <../../language/ownership/ThreadBoundaries.rst>`_
for the restrictions on calls from C.

`Backend <index.rst>`__
