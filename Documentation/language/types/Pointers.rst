.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Pointers
========

A pointer holds an address. Use ``&x`` to take the address of a
location and ``*p`` to read or write the location at address ``p``.

.. code-block:: text

   pub fn<int> main() {
       int count = 4;
       int other = 8;
       int* p = &count;
       *p += 1;
       p = &other;
       return count + *p;
   }

The program returns 13. Writing ``*p += 1`` changes ``count`` to 5. Writing
``p = &other`` redirects the pointer, so ``*p`` now reads 8. Declaring
``int* p := &count;`` would prevent the redirection while still allowing
changes to ``count`` through ``*p``.

Nullable pointers and targets
-----------------------------

The position of ``?`` determines what can be absent.

* In ``int*? p = null;`` the pointer itself is absent. After
  ``p = &count;`` you can read ``*p``. If you assign a possibly absent
  pointer, check ``p != null`` before dereferencing it. Assigning ``null``
  undoes any previous check. In ``int**?`` only the outer pointer can
  be absent.
* In ``int?* p = &value;`` the pointer refers to an integer that can be
  absent. The type of ``&value`` stays ``int?*`` even inside
  ``if (value != null)``. Writing through ``p`` or through an ``int?&``
  reference updates the same nullable variable.

.. code-block:: text

   pub fn<int> main() {
       int? value = null;
       int?& alias = value;
       def p = &value;
       *p = 42;
       int saved = alias;
       *p = null;
       return value |value != null|;
       return saved;
   }

The write through ``*p`` makes 42 visible through ``alias``. The next write
clears ``value``. The program returns the saved copy, 42.

Read-only access
----------------

A `read-only reference <References.rst#read-only-and-nullable-references>`__
such as ``int& view := count;`` follows changes to ``count``. The target can
be immutable or have a numeric constraint. You can pass ``view`` to another
read-only reference. Taking ``&view`` gives a pointer to read-only storage.

Read-only access to a pointer and read-only access to its target have
different effects. With ``int*& slot := p;`` you cannot assign to ``slot``.
Redirecting ``p`` still changes which integer ``*slot`` refers to, and
``*slot = 7;`` updates that integer. A ``final int*& slot`` parameter works
the same way during a call.

Use ``const int* p`` to give ``p`` read-only access to an integer. For a
mutable integer, ``&x`` produces ``int*``. If ``x`` is an
immutable binding or a read-only reference,
``&x`` produces ``const int*``. Either type can initialize ``p``. Changes
through another writable name remain visible.

.. code-block:: text

   pub fn<int> main() {
       int count = 40;
       const int* view = &count;
       count += 2;
       return *view;
   }

This returns 42. The ``=`` binding lets ``view`` take another address.
Writing ``const int* view := &count;`` also fixes the address held in
``view``. See `Read-only pointer parameters
<Pointers.rst#read-only-pointer-parameters>`__ for nested pointers.

How long a pointer stays valid
------------------------------

You can copy a pointer into another local or pass it to a function with
`pointer parameters <Pointers.rst#pointer-parameters>`__. The target must
live long enough for every place you store the pointer. For example, saving
the address of a local from an inner block in a pointer declared outside
that block causes ``C3147``. The same rule applies if you store the address
through another pointer.

For a writable chain of pointers, the inner pointers must agree on how long
their targets live. An ``int**?`` local initialized from another chain keeps
the lifetime of that chain’s inner pointer. If you initialize it to
``null``, Cloth uses the local’s scope instead.

If a pointer could refer to more than one variable, a write must be valid for
every possible destination. Here ``*dst`` could belong to the caller. Saving
``&n`` there would leave the caller with an address that expires when
``store`` returns. Cloth rejects the write with ``C3147``.

.. code-block:: text

   fn store(int** out, bool pick) {
       int n = 1;
       int* p = &n;
       int** dst = if (pick) out else &p;
       *dst = &n;
   }

To fix ``store``, have the caller pass a pointer to an integer that already
exists and update the integer through that pointer. If ``out`` points to a
writable pointer, ``**out = n;`` copies the integer into the caller’s storage.

A single assignment selects its destination before evaluating the right
side. Redirecting ``dst`` during that evaluation cannot change where the
write goes. Multiple assignment evaluates all results before writing them,
so ``p, q = q, p;`` exchanges two addresses.

Cloth checks lifetimes across loop iterations. It accounts for writes made
by a deferred binding when the program reads that binding.

For ``T& cell = items[i];`` and ``def p := &items[i];``, see
`Borrowing fixed-size array elements <../arrays/Borrowing.rst#borrowing-fixed-size-array-elements>`_
and `Borrowing growable array elements <../arrays/Borrowing.rst#borrowing-growable-array-elements>`_.
To forward a caller's address through a function result, see
`Returning a borrowed pointer
<Pointers.rst#returning-a-borrowed-pointer>`__.

Pointer parameters
------------------

A direct Cloth call can borrow a non-null pointer for the duration of
the call. Pass an address such as ``&a`` or an existing pointer of the
matching target type. The callee receives its own copy of the address.

.. code-block:: text

   fn redirect(int* p, int* other) {
       p = other;
       *p = 7;
   }

   pub fn<int> main() {
       int a = 2;
       int b = 0;
       def p = &a;
       redirect(p, &b);
       return *p + b;
   }

This returns 9. The caller's ``p`` still points at ``a``, and the callee
wrote 7 into ``b``. Declaring ``final int* p`` fixes the callee's copy
and still permits a write through ``*p``. An optional parameter can
default to an earlier pointer, and a scalar default can read its target.

You can forward a pointer to another function, including one imported from
another file. With ``int** slot`` you can write the integer through
``**slot``. Replacing ``*slot`` requires an address that stays valid for the
caller. Cloth rejects an address of a local variable or a borrow from an
independent parameter because it cannot establish that lifetime.

A parameter of type ``T*?`` accepts a matching pointer, a matching
nullable pointer, or ``null``. Check for presence before dereferencing.
With ``int count = 42;``, this function returns 42 for
``readOrZero(&count)`` and 0 for ``readOrZero(null)``.

.. code-block:: text

   fn<int> readOrZero(int*? p) {
       return *p |p != null|;
       return 0;
   }

The `return guard <../guards/Jumps.rst>`_ checks
``p != null`` before evaluating ``*p``. Assigning ``p = null;`` clears the
callee's copy. When ``p`` is present, a write through ``*p`` updates
the caller's target. An optional parameter can default to ``null`` or to an
earlier pointer of a compatible type.

An ``int?*`` parameter points to a nullable integer. Even with
``final int?* p`` the function can write ``*p = null;``. Check the integer
again after the call.

An ``int*?&`` parameter lets the function clear the caller’s pointer itself.
Check the pointer again before dereferencing it.

Read-only pointer parameters
~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Declare ``const int* p`` to read an integer through its address. A write
such as ``*p = 7;`` is a compile error. The caller can supply either a
writable or a read-only pointer. If overloads accept both, a writable
pointer selects ``int*`` and a read-only pointer selects ``const int*``.

.. code-block:: text

   fn<int> read(const int* p) = *p;

   pub fn<int> main() {
       int answer := 42;
       def p = &answer;
       return read(p);
   }

The program returns 42. The ``const`` in ``const int* p`` prevents writing the
integer through ``p``. To prevent the function from redirecting ``p`` as well,
use ``final const int* p``. With ``final int* p`` the function can still write
the integer.

A parameter default can call ``read(&n)`` on an earlier integer. If a
default produces a pointer, its target must outlive the evaluation. An
earlier reference parameter can provide such a target in the caller.

In ``const int?*``, the integer slot can hold ``null``. In ``const int*?``,
the pointer itself can hold ``null``. Passing the first type to a reader
preserves a presence check on its target if the call has no other way
to write that slot.

For two levels of indirection, read ``const`` next to the type it
protects.

* ``int* const* pp`` lets you read the intermediate pointer and write the
  integer with ``**pp = 7;``. You cannot replace ``*pp``.
* ``const int** pp`` lets you replace ``*pp`` with a pointer to a read-only
  integer. You cannot assign through ``**pp``.

A conversion can drop write access at the outer pointer layer. The type stored
there must match exactly, so you cannot pass ``int**`` to a ``const int**``
parameter.

Returning a borrowed pointer
----------------------------

A concrete Cloth function can return one pointer into its
caller's storage. Write the pointer type in the usual result brackets.
This program returns 42.

.. code-block:: text

   fn<int*> same(int* p) = p;

   pub fn<int> main() {
       int count = 41;
       *same(&count) += 1;
       return count;
   }

The write through ``*same(&count)`` increments the caller’s ``count``. Every
path that returns an address must get it from the same pointer or reference
parameter. For example, ``fn<int*> addr(int& n) = &n;`` returns the address of
the caller’s integer and ``fn<int*> inner(int** pp) = *pp;`` returns a pointer
stored by the caller.

A ``const int*`` result allows read access. A ``T*?`` result can also be
``null``. Cloth infers the source of a returned pointer from the function
body. A recursive call that requires this information before inference
finishes causes ``C3147``.

Reassigning a by-value parameter changes which address it holds. A copy
saved before reassignment still designates the original target. Returning
``&local``, or returning ``p`` after assigning ``p = &local;``, produces
``C3147``. At the call site, the result inherits the lifetime of the
argument captured in written order. An omitted pointer argument follows
its default back to the earlier argument it borrows.

When passing a pointer to a pointer, distinguish the slot passed to
the function from the address it contains. This program returns 42.

.. code-block:: text

   fn<int*> inner(int** pp) = *pp;
   fn<int*> relay(int* p) = inner(&p);

   pub fn<int> main() {
       int n = 41;
       *relay(&n) += 1;
       return n;
   }

``relay`` owns the local pointer slot ``p``. The result of ``inner``
points to ``n``, which belongs to the caller. Returning ``&p`` itself
from a function with result type ``int**`` would produce ``C3147``.
If a later argument redirects ``p``, a function reading ``*pp`` sees
the address in the slot when the function starts.

A caller can pass a stored field or array cell to ``same``. The returned
pointer retains the original deletion or array invalidation checks, including
across a native library boundary.

`Types <index.rst>`__
