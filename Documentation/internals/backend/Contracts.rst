.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Preconditions and invariants
============================

For ``CallableGuard`` and ``TypeGuard``, `checkContract
<../../../Compiler/Backend/src/lowering/contracts/contracts.co>`_ lowers each child
in order. A successful check leads to the next test. The failure branch
reports that child's source span and, for a list, its position and the
total count. See the `guard list tests
<../../../Compiler/Tests/Frontend/Driver/guard-lists.co>`_.

The selected function or method checks its preconditions after binding
the parameters. An inherited list uses the original declaration's names
with the implementation's receiver and parameter storage. The final
success branch enters the body. A failure reports ``C5001`` and exits
with status 1.

After evaluating arguments and defaults, the caller records its location
in a thread-local slot. A guarded callee takes that location before
evaluating its first condition and keeps it for the whole list. Nested
calls get their own locations. An
indirect caller clears the slot on return in case the selected function
had no guard. This keeps the calling convention unchanged. See the
`entry checks <../../../Compiler/Tests/Frontend/Driver/callable-guards.co>`_
and `separate library test <../../../Compiler/Tests/Frontend/Driver/callable-guard-library.test>`_.

Checking owners after writes
----------------------------

Lower a ``TypeGuard`` to a check that accepts a struct address or class
handle and a source location. A completed literal supplies the struct
snapshot. The outermost ``::new`` installs the concrete class check on
the object, preserving derived guards through base handles. It calls
the nearest guarded base first. The runtime defers the host's check
until a state transition and its entry hook finish, and suppresses it
during destruction.

Field projections retain the enclosing storage. Struct method receivers and
borrow records carry the outer checks through calls. After a write the
runtime checks the innermost affected value first and works outwards.

A grouped assignment collects the affected owners and checks each once after
a sequence of direct stores. It finishes pending checks before invoking a
setter, a mutating operator or a destructor. See `invariant lowering
<../../../Compiler/Backend/src/lowering/contracts/invariants.co>`_, the
`owner records <../../../Compiler/Runtime/include/cloth/object.h>`_ and the
`native tests <../../../Compiler/Tests/Frontend/Driver/type-guards.co>`_.

Source locations
----------------

A failed invariant reports ``C5002``. For both guard failures,
`source lowering <../../../Compiler/Backend/src/lowering/intrinsics/system_exit.co>`_
embeds the path, original lines, first line number and byte offsets of
each label in a constant ``ClothDiagnosticSite``. The `runtime reporter
<../../../Compiler/Runtime/src/process_diagnostic.c>`_ highlights the
operation first and the declaration second. The two excerpts can come
from different modules. A shared line needs only one source panel.
The runtime never opens the source files.

`Backend <index.rst>`__
