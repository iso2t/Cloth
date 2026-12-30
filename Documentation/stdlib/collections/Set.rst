.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Set
===

A ``std::Set<T>`` keeps one entry for each distinct value. Import
``std::collections`` and call ``add`` to insert a value. The first insertion
succeeds. Adding an equal value leaves the set unchanged.

.. code-block:: text

   using std::collections;

   fn<bool> acceptsOnce() {
       def names = std::Set<string>::new;
       bool first = names.add("Ada");
       bool again = names.add("Ada");
       return first && !again;
   }

Only the first call to ``add`` returns true, so ``acceptsOnce()`` returns
true. The set compares entries in insertion order with ``==``. Under the
`default equality rules
<../../language/operators/Equality.rst#default-equality>`__, two structs of
the same type with equal fields count as the same entry.

The methods ``add``, ``contains`` and ``remove`` each take a ``T`` and return
a ``bool``. Use ``contains(value)`` to test membership. A call to
``remove(value)`` returns true if it removed the entry. Use ``size()`` for the
count as a ``usize``, ``isEmpty()`` to test for zero entries and ``clear()``
to remove them all.

A loop calls ``operator foreach()`` to capture a ``Snapshot<T>`` in
insertion order. Removing and re-adding a value places it last in the next
`snapshot <Snapshot.rst>`__.

Adding an owned duplicate releases the unused argument. See `ownership in
collections <../../language/ownership/Collections.rst>`__.

`Collections <index.rst>`__
