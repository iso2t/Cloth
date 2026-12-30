.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ownership in collections
========================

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

By the time ``list.clear()`` runs, ``shared`` owns item 1 and ``taken`` owns
item 2. The list destroys only item 3. Its destructor prints ``3``, then
``main`` prints ``103`` using the two surviving items. At the end of ``main``
their destructors print ``2`` and ``1``.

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

``OwningList`` has `separate rules <../../stdlib/collections/OwningList.rst>`_.

`Ownership <index.rst>`__
