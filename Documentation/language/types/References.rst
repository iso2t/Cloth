.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

References
==========

A reference gives a storage location another name. For example, after
``int& alias = count;``, assigning to ``alias`` updates ``count``.
Reading the reference in a value binding copies the current value.
The target must live for as long as the reference can be used.

You can refer to a stored integer, floating-point value, boolean, character,
class handle or pointer. Fields and array elements can also be borrowed. If
the target is a numeric local with a `constraint
<../guards/Constraints.rst>`_, each write through the reference must satisfy
it.

References and addresses
------------------------

.. code-block:: text

   pub fn<int> main() {
       int count = 2;
       int& alias = count;
       def saved = alias;
       alias += 1;
       def p = &count;
       int** pp = &p;
       **pp = *p + 1;
       return count ** saved;
   }

The program returns 16. ``saved`` gets a copy of the original 2. The update
through ``alias`` changes ``count`` to 3. The assignment through ``**pp``
changes it to 4. The last line raises 4 to the power 2.

Notice the three uses of ``**``. In ``int**`` it declares a pointer to a
pointer. In ``**pp`` it dereferences twice. Between ``count`` and ``saved`` it
means exponentiation.

A call that returns ``int&`` can also supply the slot in
``int& alias = slot(count);``. To copy its current integer, write
``def saved = slot(count);``. See `Returning a borrowed reference
<References.rst#returning-a-borrowed-reference>`__.

Borrowing a stored field
------------------------

A field of a mutable struct local can supply a writable reference.
Replacing the struct updates the field at the same location.

.. code-block:: text

   typedef<struct> Count { pub int value; }

   pub fn<int> main() {
       Count current = {1};
       int& n = current.value;
       current = {40};
       n += 2;
       return current.value;
   }

This returns 42. An immutable struct local supplies a read-only field
borrow. Borrowing an inline field requires a non-nullable struct slot.
A struct returned by a function or index getter is a copy. Bind the
copy to a local to borrow one of its fields.

A class field can also supply a reference or pointer, including an
inline struct field such as ``box.cell.value``. Its address can be used
in the block that captures it and forwarded to direct calls. Rebinding
the class handle leaves the borrow attached to its original object.
See `Class handles and stored fields
<References.rst#class-handles-and-stored-fields>`__.

Reference parameters
--------------------

A Cloth function can take a writable scalar reference.
Pass the variable directly. This program returns 3.

.. code-block:: text

   fn bump(int& n) {
       n += 1;
   }

   pub fn<int> main() {
       int count = 2;
       bump(count);
       return count;
   }

Change the parameter to ``int n`` and the same caller returns 2. With
``int& n`` you must pass a writable location of exactly the declared type. It
can be a variable, a stored field, an array element, a local reference or a
dereferenced pointer. See `Borrowing fixed-size array elements
<../arrays/Borrowing.rst#borrowing-fixed-size-array-elements>`_ and `Borrowing
growable array elements
<../arrays/Borrowing.rst#borrowing-growable-array-elements>`_ for how long a
cell stays valid.

Cloth evaluates the arguments once in the order written. Two reference
parameters can refer to the same variable. A write through either one is
immediately visible through the other.

When the caller's numeric local has a declaration guard, a write through
the parameter checks the caller's bounds before storing the value. The
same rule applies to a write through a pointer parameter. See
`Numeric binding constraints <../guards/Constraints.rst>`_.

Read-only and nullable references
---------------------------------

A ``final int&`` parameter lets a function read the caller’s integer without
changing it through that parameter. You can pass a mutable, immutable or
constrained local, a parameter, another reference or a dereferenced pointer.
A literal, a computed value or a deferred binding has no suitable storage.
The integer widths must also match.

.. code-block:: text

   fn<int> observe(final int& view, int& writer) {
       writer += 1;
       return view;
   }

   pub fn<int> main() {
       int count = 41;
       int& view := count;
       return observe(view, count);
   }

The program returns 42. Both parameters refer to ``count``. When ``writer``
increments it, ``view`` sees the new value. The function can forward ``view``
to a read-only parameter or pass ``&view`` as a ``const int*``. Assigning to
``view`` or passing it to a writable reference is a compile error.

A function with a writable ``int?&`` parameter can set or clear the caller’s
nullable integer. Check for ``null`` again after the call. A ``final int?&``
parameter preserves an earlier check if the function has no other way to
change the integer.

.. code-block:: text

   fn clear(int?& slot) { slot = null; }

   pub fn<int> main() {
       int? value = 42;
       clear(value);
       return value |value != null|;
       return 0;
   }

The call to ``clear`` sets ``value`` to ``null``, so the guarded return is
skipped and the program returns 0.

Overloads with reference parameters
-----------------------------------

* With overloads taking ``int`` and ``int&``, a writable integer local
  matches both. The call is ambiguous. A literal or an immutable
  integer selects the value overload.
* With ``int`` and ``final int&``, even an immutable integer local matches
  both. A literal still selects the value overload.
* Declaring both ``f(int& x)`` and ``f(final int& x)`` gives a duplicate
  signature. The ``final`` modifier alone cannot distinguish overloads.

Reference parameters require a direct call. You can use them with functions
imported from other source files. `Native libraries
<../../compiler/driver/Libraries.rst>`__ can also export functions that take
references to scalar storage.

Class handles and stored fields
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A plain ``Box`` parameter receives a copy of the object handle. A
``Box&`` parameter can also replace the handle in the caller's slot.
Taking ``&box`` gives a pointer to that slot. Taking ``&box.value``
captures the field on the object selected at that point.

.. code-block:: text

   typedef<class> Box(pub def<int> value, bool ready) {
       pub Box(int n) : (n, true) {}
   }

   fn replace(Box& slot, Box next) { slot = next; }

   pub fn<int> main() {
       Box box = Box::new(1);
       Box other := Box::new(40);
       def field := &box.value;
       replace(box, other);
       *field = 2;
       return box.value + *field;
   }

The program returns 42. The pointer ``field`` still refers to the first box,
so ``*field = 2`` updates that box. The call to ``replace`` made ``box`` an
alias for ``other``, so ``box.value`` reads 40.

If you pass a fresh instance instead of ``other``, ``box`` takes ownership
of the replacement and destroys the instance it previously owned.

When you pass ``box.value`` to an ``int&`` parameter, Cloth selects the field
as it evaluates that argument. A later argument can rebind ``box`` without
redirecting the reference. See `Aliases and lifetime
<../ownership/Aliases.rst>`_ for what happens if the object is destroyed
during the call.

Returning a borrowed reference
------------------------------

Write ``fn<int&>`` to return a writable integer slot. Binding the result
with ``int&`` gives that slot another name. Using the call in a value
binding reads the integer at the time of the call.

.. code-block:: text

   fn<int&> slot(int& n) = n;

   pub fn<int> main() {
       int count |0..3| = 1;
       int& alias = slot(count);
       def saved = slot(count);
       alias = 2;
       return 10 * saved + count;
   }

This returns 12. The write through ``alias`` changes ``count`` to 2,
and ``saved`` still holds 1. Changing the write to ``alias = 3;`` stops
the program with ``binding constraint violated``. The upper endpoint of
``0..3`` is exclusive.

A concrete Cloth function can return one reference to a scalar. Every
returning path must select writable storage of the declared type from the same
caller parameter. The function can return the reference parameter directly,
dereference a pointer parameter as in ``fn<int&> cell(int* p) = *p;``, or use
a local alias for either.

Returning a reference to a local variable or a by-value parameter itself
causes ``C3147``. Returning a temporary or a read-only view causes ``C3146``.

Pass ``slot(count)`` to another reference parameter to forward the slot,
or take ``&slot(count)`` to get its pointer. Each evaluates the call once.
A reference returned from an ``if`` expression takes its slot from the
selected arm. Stored fields and growable array cells passed by the caller
retain their deletion and invalidation checks, including across a native
library call.

Writing through a reference result
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A call returning writable ``T&`` can appear on the left of ``=`` or a
compound assignment. For example, ``slot(count) = 2;`` assigns 2 to
``count``. A numeric result also supports postfix ``++`` and ``--``.
End each write with a semicolon.

.. code-block:: text

   fn<int&> counted(int& n, int& calls) {
       calls++;
       return n;
   }

   pub fn<int> main() {
       int count |0..3| = 1;
       int calls = 0;
       counted(count, calls) += 1;
       return 10 * calls + count;
   }

The program returns 12. Cloth calls ``counted`` once, reads 1 from
``count``, and stores 2. Changing the statement to
``counted(count, calls) += 2;`` attempts to store 3 and stops with
``binding constraint violated``. With the
`assignment guard <../guards/Assignments.rst>`_
in ``counted(count, calls) += 1 |count == 0|;``, Cloth skips the call
and the update. The program returns 1.

Cloth selects the destination before evaluating the right side. A compound
assignment also reads the old value then. Redirecting a pointer during
evaluation cannot redirect the write. If the right side destroys the object
that owns a field or invalidates a borrowed element, the write fails.

For a function returning ``T*``, dereference the result explicitly, as in
``*address(count) = 2;``.

`Types <index.rst>`__
