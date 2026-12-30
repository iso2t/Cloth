.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Collections
===========

Import ``std::collections``. Choose a collection by how you want to
retrieve its elements. Each class starts empty. For example,
``std::List<int>::new`` creates an empty list of integers.

By index or key
---------------

* `List <List.rst>`__ — Read and update elements by position.
* `OwningList <OwningList.rst>`__ — Give a list ownership of every instance.
* `Set <Set.rst>`__ — Keep one entry for each distinct value.
* `Map and MapEntry <Map.rst>`__ — Associate keys with possibly nullable values.

By removal order
----------------

* `Queue, Stack and Deque <Queues.rst>`__ — Take the oldest entry, the newest entry or either end.

Iteration and lifetime
----------------------

* `Snapshot <Snapshot.rst>`__ — Define a traversal for a custom collection.
* `Ownership in collections <../../language/ownership/Collections.rst>`__ — Store, borrow, remove and destroy entries.
* `Iteration <../../language/control-flow/Iteration.rst#collection-iteration>`__ — What happens if a loop changes a collection?

`Standard library <../index.rst>`__
