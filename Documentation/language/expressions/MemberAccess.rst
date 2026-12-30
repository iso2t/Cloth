.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Member access
=============

Use ``.`` to read a field or call a method. When a receiver can be ``null``,
use ``?.`` to perform the access only when the receiver is present.

.. code-block:: text

   fn<usize?> find(string? text) = text?.indexOf("needle");
   fn<bool> hasNeedle(string? text) = text?.contains("needle") ?: false;

When ``text`` is null, Cloth skips the call and its arguments. In ``find``,
the result can be null for two reasons. The string might be absent, or the
search might find no match. Either way, the result type is ``usize?``.

In ``hasNeedle``, ``contains`` returns a plain ``bool``. The guard makes it
nullable, and ``?: false`` supplies the answer when ``text`` is absent.

You can guard a call with no results as a statement. A call with several
results cannot use ``?.``.

In ``read() |> receiver?.process(_)``, ``read()`` runs even when
``receiver`` is absent. See `guards and nullable values in pipelines
<Pipelines.rst#guards-and-nullable-values>`_.

A check such as ``if (item != null)`` lets the branch use ``item`` directly.
The same rule applies to a field or a known array slot while the compiler
can establish that it still holds the checked value. Assigning a value
known to be present also establishes presence. For example, after
``item.count = 41;`` and ``item.count++;``, a nullable integer field
``item.count`` can be read directly as 42. Check again after a write
that might store null or a call that can change the location.

Guarded field reads
-------------------

Use ``sample?.value ?: 7`` to read an integer field from a nullable
struct. The receiver is evaluated once. A present field holding 42 or 0
returns that value. If ``sample`` is null, the field read is skipped and
the fallback supplies 7.

If the field itself can be null, its absence also selects the fallback.
In ``maybe?.sample?.value``, each guard checks its own receiver. The
`nested example <../../../Compiler/Tests/Frontend/Driver/Inputs/guarded-struct-field-values.co>`_
also shows when a fallback with a side effect runs.

`Expressions <index.rst>`__
