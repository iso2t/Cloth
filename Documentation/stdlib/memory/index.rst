.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Moving a value
==============

Import ``std::memory`` to transfer a class instance, array, struct or
`variant <../../language/ownership/AggregateOwnership.rst#variant-payloads>`__.
Both overloads return the previous value as ``T``.

``move<T>(T type)``
   Consume a local or take the value of a nullable field or array
   element. The slot in the container becomes empty.
``move<T>(T type, T replacement)``
   Take a field or element and leave a replacement in its place.
   Use this form when the slot must always hold a value.

.. code-block:: text

   using std::memory;

   typedef<class> Item(pub int id);

   pub fn<int> main() {
       Item[] items = [Item::new(7)];
       def first := std::move(items[0], Item::new(2));
       return first.id + items[0].id;
   }

The variable ``first`` takes the original item with ID 7. The array still
holds one item, now with ID 2, so the sum is 9. See `moving an instance
<../../language/ownership/Moving.rst>`__ for evaluation order, the lifetime
of aliases and attempts to move a value you do not own.

`Standard library <../index.rst>`__
