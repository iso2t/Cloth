.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ownership in fields and arrays
==============================

A class field owns a child when it receives a new instance, a moved
instance or an owned function result. This works in constructor arguments,
field initializers and later assignments. Copying a handle from an existing
owner gives the field an alias. Only one field can own the child.

.. code-block:: text

   using std::console;

   typedef<class> Child(pub int id) {
       pub ~Child { std::println(id); }
   }

   typedef<class> Parent(pub Child owned, pub Child shared) {
       pub ~Parent { std::println(owned.id + shared.id); }
   }

   pub fn<int> main() {
       def shared := Child::new(7);
       if (true) {
           def parent := Parent::new(Child::new(3), shared);
       }
       std::println(shared.id + 10);
       return 0;
   }

The parent's destructor can read both children and prints their sum, ``10``.
Only the child with ID 3 belongs to the parent, so its destructor prints ``3``
next. The local ``shared`` still owns child 7. That lets ``main`` print ``17``
before the last destructor prints ``7``.

Cloth runs the parent's destructor and each base destructor before
destroying owned fields in reverse declaration order, starting with the
most derived class. This cleanup also runs for classes without a declared
destructor. Replacing an owned child installs the new value before
destroying the previous child. Assigning ``null`` to a nullable field
releases its child. Assigning the same instance leaves it alive.

Returning a field or array element from a locally owned class transfers its
owned instances when the class leaves scope. This includes nested class,
struct and array fields. The parent destructor can still inspect them before
cleanup. If the result also returns the parent, its children stay with it.
A ``List`` or ``OwningList`` entry remains a visitor. Use ``removeAt`` to
transfer it.

Arrays and struct fields
------------------------

An array element or struct field can own a class instance under the same
rules as a class field. Copying the array or struct gives the destination
independent storage. Both copies refer to the same instances, and the
original keeps ownership. Passing a named value to a function works the
same way. Use ``std::move`` to transfer its ownership instead.

.. code-block:: text

   using std::console;

   typedef<class> Item(pub def<int> id) {
       pub ~Item { std::println(id); }
   }
   typedef<struct> Row { pub Item item; }

   pub fn<int> main() {
       Row[] rows = [{Item::new(1)}];
       if (true) {
           Row[] copy = rows;
           copy[0].item.id = 2;
           copy[0].item = Item::new(3);
       }
       std::println(rows[0].item.id + 10);
       return 0;
   }

The first write changes the ID of the shared item to 2. The second gives the
copied row a different item. Its destructor prints ``3`` when the block ends.
The original row still owns the item with ID 2, so ``main`` prints ``12`` and
the last destructor prints ``2``.

If the owner goes away first, accessing the instance through a surviving
copy reports a deleted-instance error.

* Replacing a value or calling ``clear()`` destroys the children it owns.
  Cleanup visits fields in reverse declaration order and array elements
  from last to first. Self-assignment preserves ownership.
* Growing a buffer or shifting elements preserves ownership with each
  moved cell. ``removeAt(i)`` transfers an owned element to its result.
  Discarding that result destroys it. Removing an alias yields an alias.
* Returning a value transfers ownership of instances in the result that
  belong to locals or elements leaving scope. This also works when you
  return just one field or element. A caller that already owns a passed-in
  instance keeps it.
* Reading ``makeRow().item`` into a local transfers the item if the
  temporary row owned it. Reading ``row.item`` from a named row leaves
  the owner in place.

The same rules apply to arrays and structs stored in class fields
and state payloads. A state can also own a fresh class
instance directly. Leaving the state destroys the instances it owns.

Moving arrays and structs
-------------------------

``consume(std::move(rows))`` gives the parameter the array and every
class instance it owns, including those inside nested arrays and structs.
The same rule applies to a struct passed by value. A borrowed handle
stays borrowed, even when it refers to an instance owned elsewhere in
the same array.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }
   typedef<struct> Row { pub Item item; }

   fn consume(Row[] rows) {
       std::println(rows[0].item.id + 100);
   }

   pub fn<int> main() {
       Row[] rows = [{Item::new(1)}, {Item::new(2)}];
       Row[] copy = rows;
       consume(std::move(copy));
       std::println(10);
       consume(std::move(rows));
       std::println(20);
       return 0;
   }

Both calls to ``consume`` print ``101``. Only the second call destroys any
items.

The first call takes ``copy``, whose fields are aliases. Both items survive
until after ``main`` prints ``10``. The second call takes ``rows``, which owns
both items. The destructors print ``2`` and ``1`` before ``main`` prints
``20``.

* Moving a local or value parameter consumes its binding. A later use
  produces ``C3161``, including when only one path moved the value.
  Moving a nullable local transfers its current value, including ``null``.
* A parameter can pass the value on with ``std::move(rows)`` or return
  it with ``return std::move(rows);``. Passing a named array without a
  move gives the parameter its own copy to forward. A fresh literal
  gives the parameter any new instances it contains.
* In ``return rows, std::move(rows);``, the first result holds aliases
  and the second owns the original items. Discarding the second result
  destroys those items at the end of the statement.
* A writable field or element keeps its place in the container.
  ``std::move(box.rows, [])`` leaves an empty growable array in the box.
  ``std::move(groups[i], replacement)`` leaves the replacement at index
  ``i``. Omitting the replacement requires a nullable slot and leaves
  ``null``. Taking from an empty slot fails at runtime.
* An unused move result is cleaned up at the end of the statement.

Pointers into a moved array
---------------------------

In ``target = std::move(source);``, an alias to a class instance still reaches
that instance. A pointer to an array element stays with the original storage
of ``source``. Cloth can reuse the buffer of a growable array when possible
and keeps separate storage for ``target`` when needed.

Replacing ``target`` invalidates pointers to its previous growable array
elements. The same applies to pointers into the old array after
``std::move(box.rows, [])``.

Variant payloads
----------------

A `variant <../declarations/Variants.rst>`__ owns only its active payload.
A fresh instance or an explicitly moved owner becomes an owned field.
Passing an existing class handle creates an alias. Copying the variant
copies its value fields and keeps the original owners in place.
Replacing the variant releases the previous payload's owned resources,
even when the new value has a different case.

Matching a named variant preserves its owners. Matching a fresh value
or ``std::move`` of a local lets the selected arm take the owned fields
it binds. A guard can read a binding. Trying to move it during the
guard produces ``C3161``. The same rule applies to nested bindings.
For example, in ``.Ok(.Data(child), 1)`` the child stays in the subject
until both case tests, the literal test and any guard succeed. A failed
test or guard leaves the payload available to the next arm.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }
   typedef<variant> Packet { pub Data(Item child), pub Empty; }

   fn<Item> take() {
       Packet p := .Data(Item::new(7));
       return std::move(p)... {
           when .Data(x) |x.id < 0| = Item::new(0);
           when .Data(x) = x;
           when .Empty = Item::new(1);
       };
   }

   pub fn main() {
       def item := take();
       std::println(item.id + 10);
   }

The first guard fails. The second arm returns the item to ``main``,
which prints 17. Its destructor then prints 7 once. A discarded
owned field stays with the captured subject until cleanup.

The same rules apply to `result propagation <../../stdlib/results/index.rst>`__.
With ``std::try(result)`` a named result keeps its owners. With
``std::try(std::move(result))`` or a fresh result, an owned payload can
transfer to the success value or the returned error. A class alias still
depends on its original owner. On failure the return protects the error
before releasing local owners, pending arguments, temporaries and completed
fields of partially built aggregates.

`Ownership <index.rst>`__
