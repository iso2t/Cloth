.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Object ownership
================

Use ``Type::new(...)`` to construct a class instance. An ordinary local
that receives the new instance owns it. Copies are aliases and do not
keep the instance alive. For constructor arguments and visibility, see
`Constructors <../expressions/Calls.rst#constructors>`_.

Local owners
------------

Cloth destroys local owners' instances in reverse declaration order
when execution leaves a block. This also happens on ``return``, ``break``
and ``continue``. A loop body gets a new set of locals on each iteration.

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

These rules cover named local owners. Storing a handle in an ordinary
field or array does not transfer ownership. An instance constructed
directly in such storage still needs explicit deletion or transfer to an
owning list. A temporary with no receiving local does not get automatic
destruction at the end of the statement.

When a local declared with ``new(value)`` holds a class handle,
``std::free(local)`` from ``std::memory`` releases the cell holding the handle.
Copies of the handle can still access the instance. See
`Heap-backed locals <../statements/Bindings.rst#heap-backed-locals>`_.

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
The original local can go out of scope while the list keeps the instance
alive. ``list.get(i)`` and ``list[i]``
return aliases. A write such as ``list[i].value = 10`` changes the object's
field.

If you try to delete an object the compiler knows belongs to a list, it
reports ``C3138``. If it can trace ownership to a specific ``append``, it
marks that call too. See the
`ownership diagnostic example <../../../Compiler/Tests/Frontend/Semantic/ownership-flow.test>`_.

An object can occupy one slot in one owning list at a time.
``removeAt(i)`` releases the object and returns a live reference to it.
A local that receives the result becomes its new owner.
To transfer it, pass that reference to the other list's ``append``.
Owning lists can contain other lists. Two lists that own each other
would form an invalid ownership cycle.

An existing alias can also delete a released object. Here ``first``
already refers to entry zero. Removing that entry makes ``first::delete``
valid. Deleting ``list`` destroys the remaining entry. See the
`owning list example <../../../Compiler/Tests/Frontend/Semantic/owning-list.co>`_.

.. code-block:: text

   list.removeAt(0);
   first::delete;
   list::delete;

Use ``list.clear()`` to delete the entries in list order and keep the
empty list available for reuse. See the `OwningList declaration
<../../../Compiler/Stdlib/StandardLibrary/src/std/collections.co>`_ for its element
types and operations.
