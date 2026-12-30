.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Object owners
=============

Use ``Type::new(...)`` to construct a class instance. An ordinary local
that receives the new instance owns it. Copies are aliases and do not
keep the instance alive. For constructor arguments and visibility, see
`Constructors <../objects/Construction.rst>`_.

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

The first line of output comes from ``other``. Its destructor prints ``2`` as
``make`` returns. Why is ``item`` still alive? Returning ``alias`` transfers
ownership of that instance to ``result``. The caller prints ``11``, then the
destructor prints ``1`` when ``main`` returns.

If a caller passes a local by name and the function returns that alias, the
caller keeps ownership.

Replacing an instance
~~~~~~~~~~~~~~~~~~~~~

Assigning a different value directly to an owning local destroys its
previous instance. Assigning the same instance through an alias keeps it
alive. A mutable local can take ownership of a new instance even if its
previous value was ``null``.

After destruction, every alias to the old instance is invalid, even if a new
instance has reused its storage.

A write through a reference or pointer can give a fresh instance to the
caller's mutable local. Copying an existing alias through that reference
changes the stored handle and leaves the original owners in place.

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

Numbers held through an interface
---------------------------------

A ``Number`` can hold a primitive number or a class instance. Copying a
primitive preserves its value and any captured bounds. Cloth releases the
shared storage when the last copy goes away. Copying a class instance
through ``Number`` gives you an alias tied to the original owner's lifetime.

`Ownership <index.rst>`__
