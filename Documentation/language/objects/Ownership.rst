.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Object ownership
================

Use ``Type::new(...)`` to construct a class instance. An ordinary local
that receives the new instance owns it. Copies are aliases and do not
keep the instance alive. For constructor arguments and visibility, see
`Constructors <../expressions/Calls.rst#constructors>`_.

Temporary instances
-------------------

If no owner takes a new instance, Cloth destroys it at the end of the
statement. A temporary used as an argument or method receiver stays alive
through the call. Cleanup runs in reverse order of construction.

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

This prints ``1``, ``105``, ``3``, ``2``, then ``4``. Discarding an owned
function result works the same way. Discarding an alias leaves its owner
in place. An ``if`` or ``while`` condition releases its temporaries after
the test, before entering the body. See the `temporary lifetime tests
<../../../Compiler/Tests/Frontend/Driver/class-temporaries.test>`_.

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
destroys ``other`` before the caller resumes. Passing a class handle to
a function gives the parameter an alias. Returning that parameter leaves
the caller's original owner in place.

Assigning a different value directly to an owning local destroys its
previous instance. Assigning the same instance through an alias keeps it
alive. Assigning a new instance to a mutable local makes that local its
owner, including when the local was previously null. A saved alias to an
instance that has gone out of scope fails the same checks as an alias to
an explicitly deleted instance. See the `scope and return tests
<../../../Compiler/Tests/Frontend/Driver/class-owners.test>`_.

A write through a reference or pointer can give a fresh instance to the
caller's mutable local. Copying an existing alias through that reference
changes the stored handle and leaves the original owners in place.

Heap cells
----------

A heap cell created with ``new(value)`` owns a fresh class instance or
an owned function result. Calling ``std::free`` on the cell destroys the
instance it still owns. Leaving scope does the same thing. Copying a
handle into the cell from a named owner gives the cell an alias.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   pub fn<int> main() {
       Item cell = new(Item::new(1));
       Item next = std::move(cell);
       std::free(next);
       def original := Item::new(2);
       Item alias = new(original);
       std::free(alias);
       std::println(original.id + 10);
       return 0;
   }

This prints ``1``, ``12``, then ``2``. Moving the cell preserves its address
and ownership. Freeing ``next`` destroys the first item. The second item
stays alive until ``original`` leaves scope.

Replacing the value in a cell destroys its previous owned instance
after installing the replacement. Assigning the same instance keeps it
alive. Assigning ``null`` to a nullable cell releases its child. The same
rules apply through references and pointers. A saved copy of a destroyed
handle fails the usual deleted-instance checks.

Returning the owned instance from a local cell transfers the instance
to the caller while scope cleanup releases the cell. Use ``return
std::move(cell);`` to transfer the cell itself. See `Heap-backed locals
<../statements/Bindings.rst#heap-backed-locals>`_ and the `heap cell tests
<../../../Compiler/Tests/Frontend/Driver/class-heap-cells.test>`_.

Class fields
------------

A class field owns a child when it receives a new instance or an owned
result from a function. This works in constructor arguments, field
initializers and later assignments. Copying a handle from an existing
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
See the `field ownership tests
<../../../Compiler/Tests/Frontend/Driver/class-fields.test>`_.

Arrays and struct fields
------------------------

An array element or struct field can own a class instance under the same
rules as a class field. Copying the array or struct gives the destination
independent storage. Both copies refer to the same instances, and the
original keeps ownership. Passing the value to a function works the same
way.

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

The same rules apply inside a class, a heap-backed array or struct, and
an array or struct stored in a state. A state can also own a fresh class
instance directly. Leaving the state destroys the instances it owns.

See the `copy and transfer tests
<../../../Compiler/Tests/Frontend/Driver/Inputs/aggregate-owners.co>`_.

Aliases and deletion
--------------------

In the following function, the compiler rejects the read through ``alias``.

.. code-block:: text

   pub typedef<class> Item(pub int value);
   fn<int> read(Item item) {
       def alias = item;
       item::delete;
       return alias.value;
   }

The diagnostic ``C3092`` points to ``alias.value`` and the earlier
``item::delete``. To keep the integer, read ``alias.value`` into a
local before deleting the instance, then return that local. See the
`deleted alias example <../../../Compiler/Tests/Frontend/Semantic/deleted-alias.co>`_.

Deleting through an alias ends the instance's lifetime for every alias.
Automatic cleanup skips an instance already deleted explicitly. Deleting
a null class reference has no effect. Two explicit deletions of the same
instance, even through different names, are an error.

Deleting through a base class or interface reference runs the concrete
class's destructor first, followed by each base class destructor. Each
destructor runs once. It can read its own fields through ``self``.
An outside alias cannot access the instance while destruction is underway.

When an argument can delete a method's receiver, the call checks the
captured receiver again after evaluating the arguments. For example,
``item.read(destroy(item))`` runs ``destroy`` and reports a runtime
error before entering ``read`` if the argument deleted ``item``.
Field assignments also check the receiver when the right-hand side can
invalidate it. A later allocation leaves every alias to the deleted
instance stale. See the `linked lifetime examples
<../../../Compiler/Tests/Frontend/Driver/class-lifetime.test>`_.

A reference or pointer to a field follows the lifetime of the captured
object. Deleting that object, directly or through its owning list, ends
access to the field. A proven use after deletion produces ``C3092``.
When deletion depends on another call, Cloth checks the original object's
handle before accessing the field. A later object can reuse the storage
and still has a different generation. See the `field borrow examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/class_borrows.co>`_.

Owning lists
------------

With ``using std::collections;``, ``std::OwningList<Item>::new`` creates
an empty list. Appending an object transfers ownership to the list.
The list keeps the instance alive when the original local goes out of
scope or the parent that owned it is destroyed. ``list.get(i)`` and ``list[i]``
return aliases. A write such as ``list[i].value = 10`` changes the object's
field.

If you try to delete an object the compiler knows belongs to a list, it
reports ``C3138``. If it can trace ownership to a specific ``append``, it
marks that call too. See the
`ownership diagnostic example <../../../Compiler/Tests/Frontend/Semantic/ownership-flow.test>`_.

An object can occupy one slot in one owning list at a time.
``removeAt(i)`` releases the object and returns a live reference to it.
A local or field that receives the result becomes its new owner.
Discarding the result destroys the instance at the end of the statement.
To transfer it, pass that reference to the other list's ``append``.
Owning lists can contain other lists. Cloth rejects ownership cycles,
including a parent appended to a list that the parent itself owns.

An existing alias can also delete a released object. Here ``first``
already refers to entry zero. Binding the result to ``removed`` keeps
that instance alive until ``first::delete``. Deleting ``list`` destroys the
remaining entry. See the
`owning list example <../../../Compiler/Tests/Frontend/Semantic/owning-list.co>`_.

.. code-block:: text

   def removed := list.removeAt(0);
   first::delete;
   list::delete;

Use ``list.clear()`` to delete the entries in list order and keep the
empty list available for reuse. See the `OwningList declaration
<../../../Compiler/Stdlib/StandardLibrary/src/std/collections.co>`_ for its element
types and operations.
