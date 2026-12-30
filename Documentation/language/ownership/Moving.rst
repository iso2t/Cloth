.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Moving an instance
==================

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

Moving ``child`` into ``parent`` leaves the alias ``view`` usable. It supplies
the ID for the first line of output, ``17``. At the end of the block the
parent prints ``107`` and the child prints ``7``. By the time ``main`` prints
``42``, ``view`` has expired.

Passing ``child`` directly to the constructor would leave ownership with the
outer local.

After a move
------------

Moving from a local consumes the binding, even if it is mutable. Cloth
reports ``C3161`` on a later use if any path to it moved the value.

A local must own a live instance. An alias or a reference cannot supply
ownership. If a call or a write through a reference leaves ownership
uncertain, the runtime checks the local before the move. For an ``Item?``
owner, check ``if (item != null)`` to use ``std::move(item)`` as an ``Item``
inside the branch.

The result follows the same rules as a new instance. A local, field,
array element or parameter can take ownership. A function can return it.
If nothing takes it, Cloth destroys it at the end of the statement.
For example, ``std::move(child);`` alone destroys the child at that point.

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

Read the nested moves from the inside out. The inner move takes item 1 from
``box.child`` and leaves ``null``. The outer move puts item 1 in the array and
gives item 2 to ``old``.

The program prints ``11``, then clearing the array prints ``1``. The local
``old`` still owns item 2, so the last two lines are ``12`` and ``2``.

Moving preserves the array's length and indices. Use ``items.removeAt(i)``
to shrink a growable array and shift later elements left.

Cloth evaluates the receiver and indices once, then evaluates the
replacement. It checks the selected slot again before transferring
ownership. If the replacement exits early, the exchange never runs.
Moving an individual instance from an empty slot or one that holds an
alias fails at runtime. Copying an array leaves its original instances
with their owners.

`Ownership <index.rst>`__
