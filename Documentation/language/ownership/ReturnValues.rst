.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Returning ownership
===================

Returning an owned instance hands it to the caller. Returning an alias
to an instance owned by the caller leaves that owner in place. A factory
can construct a result directly or move a parameter into the result.

.. code-block:: text

   using std::memory;

   typedef<class> Item(pub int value);
   fn<Item> choose(bool keep, Item item) {
       if (keep) return std::move(item);
       return Item::new(42);
   }

When ``keep`` is true, the caller receives the original item. When it's false,
``choose`` releases the owned parameter and the caller gets a new item with
value 42. Either way, the caller can bind the result, pass it on or let it
expire at the end of the statement. The same rules apply to recursive calls
and conditional results.

Returning an alias to an instance owned by a local transfers that
instance to the caller. The binding that originally owned it no longer
destroys it on scope exit. See `Local owners <Owners.rst#local-owners>`_.

`Ownership <index.rst>`__
