.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Object ownership
================

Use ``Type::new(...)`` to construct a class instance. An ordinary local
that receives the new instance owns it. Copies are aliases and do not
keep the instance alive. For constructor arguments and visibility, see
`Constructors <../expressions/Calls.rst#constructors>`_.

An interface value of type ``Number`` can hold a primitive number or a
class instance. A copy of a primitive preserves the value and any
captured bounds. Cloth releases its shared storage automatically when
the last copy goes away. A copy of a class instance through ``Number``
stays an alias and follows the original owner's lifetime. See the
`boxed number examples <../../../Compiler/Tests/Frontend/Driver/number-lifetime.co>`_.

Temporary instances
-------------------

If no owner takes a new instance, Cloth destroys it at the end of the
statement. This includes an instance used only as a method receiver.
Passing a new instance directly to a function gives its value parameter
ownership. The function cleans up its parameters in reverse declaration
order when it returns.

.. code-block:: text

   using std::console;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   fn show(Item a, Item b) { std::println(100 + a.id + b.id); }

   pub fn<int> main() {
       Item::new(1);
       show(Item::new(2), Item::new(3));
       std::println(4);
       return 0;
   }

This prints ``1``, ``105``, ``3``, ``2``, then ``4``. The first statement
discards its instance. The call to ``show`` gives ``a`` and ``b`` their own
instances. Discarding an owned function result destroys it at statement
end. Discarding an alias leaves its owner in place.
An ``if`` or ``while`` condition releases its temporaries after
the test, before entering the body. See the `temporary lifetime tests
<../../../Compiler/Tests/Frontend/Driver/class-temporaries.test>`_.

Grouped assignments
-------------------

In ``Item a, b = Item::new(1);`` both names refer to one instance.
Only one binding owns it. Write ``Item a, b = Item::new(1), Item::new(2);``
for two independent owners. A single ``std::move(item)`` can likewise
supply a shared handle. A second move from the same binding is an error.
Arrays and structs still copy their values, including any class handles.

In ``a, b ?:= pair();`` the call runs once if either slot is absent.
An unused result releases its own temporaries, including owned objects
inside a struct. If a later operand returns early, Cloth cleans up
earlier temporaries without storing any of the pending replacements.
See the `grouped ownership example
<../../../Compiler/Tests/Frontend/Driver/grouped-ownership.co>`_.

Local owners
------------

Cloth destroys local owners' instances in reverse declaration order
when execution leaves a block. This also happens on ``return``, ``break``
and ``continue``. A loop body gets a new set of locals on each iteration.
An array loop variable starts as an alias to the current item. If you
assign a new instance to that variable, the iteration owns it.

.. code-block:: text

   using std::console;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   fn<Item> make() {
       def item := Item::new(1);
       def alias := item;
       def other := Item::new(2);
       return alias;
   }

   pub fn<int> main() {
       def result := make();
       std::println(result.id + 10);
       return 0;
   }

This prints ``2``, ``11``, then ``1``. Returning the instance through
``alias`` transfers ownership from ``item`` to ``result``. The callee still
destroys ``other`` before the caller resumes. Passing a local by name
gives the parameter an alias. Returning that alias leaves the caller's
original owner in place.

Assigning a different value directly to an owning local destroys its
previous instance. Assigning the same instance through an alias keeps it
alive. Assigning a new instance to a mutable local makes that local its
owner, including when the local was previously null. A saved alias to a
destroyed instance fails a liveness check, even if another instance
has reused its storage. See the `scope and return tests
<../../../Compiler/Tests/Frontend/Driver/class-owners.test>`_.

A write through a reference or pointer can give a fresh instance to the
caller's mutable local. Copying an existing alias through that reference
changes the stored handle and leaves the original owners in place.

Scope exit and process termination
----------------------------------

Returning from ``main`` runs the same cleanup as returning from any other
function. This includes owned arguments, local instances, list entries
and the children they own. A ``break`` or ``continue`` cleans up only the
scopes it leaves.

``std::exit(code)`` and ``std::exit(code, reason)`` end the process without
unwinding the active scopes. Even ``std::exit(0)`` skips user destructors
for the owners still alive. Return a status from ``main`` when your
program relies on that cleanup. See `Ending the process
<../expressions/Builtins.rst#ending-the-process>`_ and the
`lifetime tests <../../../Compiler/Tests/Frontend/Driver/ownership-lifetime.test>`_.

Moving a class instance
-----------------------

Use ``std::move(child)`` to give another owner the instance held by a
local. The move transfers the same handle without copying the object
or allocating another instance. An ordinary copy such as ``def view := child;``
still creates an alias.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Child(pub int id) {
       pub ~Child { std::println(id); }
   }

   typedef<class> Parent(pub Child child) {
       pub ~Parent { std::println(100 + child.id); }
   }

   pub fn<int> main() {
       def child := Child::new(7);
       def view := child;
       if (true) {
           def parent := Parent::new(std::move(child));
           std::println(view.id + 10);
       }
       std::println(42);
       return 0;
   }

This prints ``17``, ``107``, ``7``, then ``42``. The parent owns the child
and destroys it when the inner block ends. The alias ``view`` works until
then. Passing ``child`` directly to the constructor would leave ownership
with the outer local.

Moving from a local consumes the binding, even if it is mutable. Cloth
reports ``C3161`` if any path reaching a later use has moved it. A local
must own a live instance. An alias or a reference cannot supply that
ownership. If a call or a write through a reference leaves ownership
uncertain, the runtime checks the local before transferring the instance.
For an ``Item?`` owner, a check such as ``if (item != null)`` lets
``std::move(item)`` supply an ``Item`` inside that branch.

The result follows the same rules as a new instance. A local, field,
array element or parameter can take ownership. A function can return it.
If nothing takes it, Cloth destroys it at the end of the statement.
For example, ``std::move(child);`` alone destroys the child at that point.
See the `class move tests
<../../../Compiler/Tests/Frontend/Driver/class-moves.test>`_.

Passing ownership to a function
-------------------------------

``read(Item::new(42))`` gives the value parameter ownership of the new
instance. For an existing local, ``read(child)`` passes an alias and
``read(std::move(child))`` transfers ownership. The function destroys
an owned instance before the caller resumes unless it returns the
instance or transfers it to another owner.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   fn<int> read(Item value) = value.id;

   pub fn<int> main() {
       def child := Item::new(7);
       std::println(read(child) + 10);
       std::println(read(std::move(child)) + 20);
       std::println(read(Item::new(42)) + 100);
       return 0;
   }

This prints ``17``, ``7``, ``27``, ``42``, then ``142``. The first call leaves
``child`` usable. The second consumes it. In the last call, the destructor
prints ``42`` before the caller adds ``100``. A saved alias becomes invalid
when the instance dies.

A function can return the owned parameter directly, or use
``std::move(value)`` to pass it on to another function, field or element.
If the function moves its parameter, passing a plain alias to it directly
produces ``C3161``.

The same rule applies to factory results, ``if`` expressions, match expressions
and default arguments. An owned result passes to the parameter. An alias
stays borrowed. When the result could be either, Cloth checks ownership
at runtime if the function tries to move the parameter.

Arguments evaluate in written order, followed by any defaults. If a
later argument exits the call early, the caller cleans up the pending
instances. See the `parameter move tests
<../../../Compiler/Tests/Frontend/Driver/parameter-moves.test>`_ and
`temporary argument tests
<../../../Compiler/Tests/Frontend/Driver/temporary-parameters.test>`_.

Moving from fields and array elements
-------------------------------------

Moving from a writable field or array element keeps its container
usable. The move returns the live instance that the slot owned.

* ``std::move(box.child)`` leaves ``null`` in a nullable field. You can
  assign a new child there later. The same rule applies to a nullable
  array element.
* ``std::move(items[i], replacement)`` installs the replacement and
  returns the previous instance. A non-nullable slot requires this form.
  Supply a constructor, an owned function result or another explicit
  move as the replacement.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }
   typedef<class> Box(pub def<Item?> child);

   pub fn<int> main() {
       def box := Box::new(Item::new(1));
       Item[] items = [Item::new(2)];
       def old := std::move(items[0], std::move(box.child));
       if (box.child != null || items::size != 1) return 1;
       std::println(items[0].id + 10);
       items.clear();
       std::println(old.id + 10);
       return 0;
   }

This prints ``11``, ``1``, ``12``, then ``2``. The array takes the box's
child and ``old`` takes the array's original item. Moving preserves
array length and indices. Use ``items.removeAt(i)`` to shrink a growable
array and shift later elements left.

Cloth evaluates the receiver and indices once, then evaluates the
replacement. It checks the selected slot again before transferring
ownership. If the replacement exits early, the exchange never runs.
Moving an individual instance from an empty slot or one that holds an
alias fails at runtime. Copying an array leaves its original instances
with their owners. See the `field and element move tests
<../../../Compiler/Tests/Frontend/Driver/member-moves.test>`_.

Automatic cleanup
-----------------

Use a narrower scope when an instance should expire before a function
returns. Any number of aliases can refer to it while its owner lives.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Enemy(pub def<int> health) {
       pub ~Enemy { std::println(health + 100); }
   }

   pub fn<int> main() {
       def enemy := Enemy::new(40);
       def first := enemy;
       def second := enemy;
       if (true) {
           def owner := std::move(enemy);
           first.health += 1;
           second.health += 1;
           std::println(owner.health);
       }
       std::println(0);
       return 0;
   }

Both aliases still reach the same instance after the move. The program
prints ``42``, then the destructor prints ``142`` when the inner block ends.
The final line is ``0``. Reading either alias afterward would fail.
See the `automatic cleanup test
<../../../Compiler/Tests/Frontend/Driver/automatic-memory.test>`_.

When updating older code, replace standalone ``new(value)`` with the value
itself and remove ``std::free(owner)``. Cloth diagnoses both forms with
``C2014``. Remove ``owner::delete`` as well. Cloth treats ``delete`` as an
unknown provider (``C3043``).

Class construction keeps its scoped spelling, including ``Type::new``,
``Type::new(...)``, ``self::new(...)`` and ``T::new(...)``. Generic constructor
bounds such as ``T: new(int value)`` still describe what a type must provide.

If code depended on a stable address, check which storage a reference
designates. A reference to a binding follows its slot. An alias to a
class instance follows the instance. See `Local storage and ownership
<../statements/Bindings.rst#local-storage-and-ownership>`_.

Class fields
------------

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

This prints ``10``, ``3``, ``17``, then ``7``. The parent can read both
children in its destructor. Leaving the block destroys the parent and
its child with ID 3. The local ``shared`` owns the other child until
``main`` returns.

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
A ``List`` or ``OwningList`` entry remains a visitor; use ``removeAt`` to
transfer it.

See the `field ownership tests
<../../../Compiler/Tests/Frontend/Driver/class-fields.test>`_ and
`field return tests
<../../../Compiler/Tests/Frontend/Driver/class-field-returns.test>`_.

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

This prints ``3``, ``12``, then ``2``. The first write through ``copy``
changes the shared instance. The second replaces just the copied field,
which now owns the new item. The original row still owns the first item.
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

See the `copy and transfer tests
<../../../Compiler/Tests/Frontend/Driver/Inputs/aggregate-owners.co>`_.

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

This prints ``101``, ``10``, ``101``, ``2``, ``1``, then ``20``. The first
call takes the copy's storage. The original still owns both items.
The second call takes the original and destroys both items in reverse
order before the caller prints ``20``.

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

In ``target = std::move(source);``, Cloth can reuse the growable array's
buffer. A visitor to a class instance in the array still sees that
instance. A pointer to an element of the local ``source`` stays with the
original storage, so Cloth keeps independent storage for ``target``
when needed. Replacing ``target`` invalidates pointers to its previous
growable array elements. The same applies to the old elements of
``box.rows`` after ``std::move(box.rows, [])``.

See the `array and struct move tests
<../../../Compiler/Tests/Frontend/Driver/aggregate-moves.test>`_ and
`move assignment tests
<../../../Compiler/Tests/Frontend/Driver/move-assignments.test>`_.

Standard collections
--------------------

An ordinary collection can hold both owners and aliases. Passing a
named class instance to ``append`` stores an alias. Passing a new instance
or ``std::move(item)`` gives the entry ownership. The same rule applies to
``insert``, ``set`` and indexed assignment.

.. code-block:: text

   using std::collections;
   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   pub fn<int> main() {
       def shared := Item::new(1);
       def child := Item::new(2);
       def list := std::List<Item>::new;
       list.append(shared);
       list.append(std::move(child));
       list.append(Item::new(3));
       def taken := list.removeAt(1);
       list.clear();
       std::println(shared.id + taken.id + 100);
       return 0;
   }

This prints ``3``, ``103``, ``2``, then ``1``. Removing the second entry
transfers its instance to ``taken``. Clearing the list destroys only item
3. The two locals release their instances when ``main`` returns.

* ``Stack.push``, ``Queue.enqueue``, both ends of a ``Deque`` and
  ``Snapshot.append`` accept values the same way. Moving an array or
  struct into an entry also transfers the children it owns.
* ``removeAt``, ``pop``, ``dequeue``, ``popFront`` and ``popBack`` transfer
  an owned entry to the result. Removing an alias returns an alias.
  Discarding an owning result destroys it at statement end.
* ``Set.add`` keeps the original entry on a duplicate. ``Map.set`` accepts
  ownership of keys and values independently. An equal key keeps its
  place and only the value changes. The call cleans up any owned
  argument it did not store. Removing a set or map entry returns a
  boolean and destroys the entry's owned instances.
* Reading an entry, copying a list, converting it to an array or
  iterating over a collection gives you aliases to its class instances.
  Replacing an entry, clearing the collection or leaving scope releases
  the instances it still owns. Access through a surviving alias then
  fails the deleted-instance check.

See the `collection ownership tests
<../../../Compiler/Tests/Frontend/Driver/collection-owners.test>`_.
``OwningList`` has `separate rules <#owning-lists>`_.

Aliases and lifetime
--------------------

A copy of a handle can outlive the instance. In this example the compiler
reports ``C3092`` at ``alias.value`` and marks the call to ``list.clear()``.

.. code-block:: text

   using std::collections;
   using std::memory;

   typedef<class> Item(pub int value);
   fn<int> read(Item item) {
       def alias := item;
       def list := std::OwningList<Item>::new;
       list.append(std::move(item));
       list.clear();
       return alias.value;
   }

To keep the integer, read it into a local before clearing the list.
See the `stale alias example
<../../../Compiler/Tests/Frontend/Semantic/deleted-alias.co>`_.

Destruction starts with the concrete class and proceeds through each base
class, even when the owner has a base or interface type. Each destructor
runs once. It can read its own fields through ``self``. An outside alias
cannot access the instance during destruction. Saving ``self`` elsewhere
in the destructor creates a visitor that expires with the instance.
The compiler also reports ``C3092`` when a discarded ``std::move(owner)``
or ``list.removeAt(i)`` destroys a known instance before a later access.

An argument can end the lifetime of a method's receiver. For example,
in ``alias.read(consume(std::move(owner)))``, the callee can finish using
the instance before ``read`` starts. Cloth rechecks the captured receiver
after evaluating the arguments. Field assignments also check the receiver
when the right-hand side can invalidate it. See the `linked lifetime examples
<../../../Compiler/Tests/Frontend/Driver/class-lifetime.test>`_.

A reference or pointer to a field follows the lifetime of the captured
object. When the compiler cannot prove whether it is still alive, Cloth
checks the handle before accessing the field. Reusing the storage for a
new object changes the generation, so the old handle stays invalid.
See the `field borrow examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/class_borrows.co>`_.

Owning lists
------------

Every entry in ``std::OwningList<T>`` owns a class instance.
Pass a constructor, an owning result or an explicit move to ``append``.
Use an ordinary `List <#standard-collections>`_ when you want to store
visitors too.

.. code-block:: text

   using std::collections;
   using std::memory;

   typedef<class> Item(pub def<int> value);

   pub fn<int> main() {
       def first := std::OwningList<Item>::new;
       def second := std::OwningList<Item>::new;
       def item := Item::new(40);
       def view := item;
       first.append(std::move(item));
       first.append(Item::new(7));
       second.append(first.removeAt(0));
       first.clear();
       view.value += 2;
       return second[0].value;
   }

This returns ``42``. Moving ``item`` consumes its binding. The visitor
``view`` follows the same instance into ``second``. Clearing ``first``
destroys only the item with value ``7``.

``list.get(i)``, ``list[i]`` and iteration give you checked visitors.
You can write a mutable field through a visitor. Passing a named handle
to ``append``, including one obtained from the list, produces ``C3138``.
If the compiler knows which call acquired the instance, it marks that
call too. If a function or conditional may return either an owner or a
visitor, the runtime checks the actual result before insertion.
See the `ownership diagnostics
<../../../Compiler/Tests/Frontend/Semantic/ownership-flow.test>`_.

``removeAt(i)`` transfers ownership to the result. Assign it to a local,
pass it to another owner or discard it to destroy the instance at the
end of the statement. ``clear()`` detaches the entries before running
destructors in list order. A destructor cannot mutate the list during
cleanup. After ``clear()`` returns, you can reuse the empty list.
Leaving the list's scope destroys any remaining entries in the same order.
See the `owning list tests
<../../../Compiler/Tests/Frontend/Driver/owning-list.test>`_.

A visitor can point back to a parent. Ownership cannot form a cycle,
even through a chain of class fields, arrays, structs, lists and state
payloads. For example, a child cannot take ownership of a list that
already owns it. Cloth rejects known list cycles during checking and
checks the parent chain at runtime for dynamic transfers. See the
`cycle and visitor tests
<../../../Compiler/Tests/Frontend/Driver/Inputs/ownership-lifetime.co>`_.

Native interop
--------------

These ownership and visitor checks apply to Cloth code. ``interop<C>``
can pass scalars and read-only byte snapshots to C, subject to a trusted
native contract for bounds, access and lifetime. See the `native interop
safety boundary <../../compiler/driver/Objects.rst#native-interop-safety-boundary>`_
before writing or importing a C binding.

Thread boundaries
-----------------

Cloth currently has no thread creation, shared-memory synchronization or
atomic operations in the language. Its owner and visitor rules assume one
designated thread executes Cloth code. ``std::move`` changes the owner in
that execution; it does not send an object to another thread. A ``final``
binding or read-only visitor does not make an object graph immutable or
safe for concurrent access.

Native C code can run workers on C-owned data. Before giving a worker bytes
from Cloth, copy them into C-owned storage and manage that copy's lifetime
and synchronization in C. Do not give a worker a Cloth owner, visitor,
reference, pointer, array storage address or callback into Cloth. The
`native interop safety boundary
<../../compiler/driver/Objects.rst#native-interop-safety-boundary>`_ applies
to those calls. Concurrent entry into Cloth from native threads and shared
access to Cloth-owned storage are outside the current safety guarantee.
