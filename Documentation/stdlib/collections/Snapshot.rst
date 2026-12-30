.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Snapshot
========

Import ``std::collections`` to define a ``foreach`` operator. Return
a ``Snapshot<T>`` with the elements in traversal order.

.. code-block:: text

   using std::collections;

   typedef<struct> Pair {
       pub int left, pub int right;

       pub operator foreach() -> std::Snapshot<int> {
           def entries = std::emptySnapshot<int>();
           entries.append(left);
           entries.append(right);
           return entries;
       }
   }

   pub fn<int> main() {
       Pair pair = {40, 2};
       int total = 0;
       for (int item <- pair) total += item;
       return total;
   }

The loop visits 40 then 2 and returns 42. ``emptySnapshot<T>()`` creates
a fresh ``Snapshot<T>``. The nested ``Snapshot.Factory`` also exposes
``empty<E>()`` to construct a ``Snapshot<E>``. ``append(T value)`` adds a
slot at the end. Each slot retains its own value and array shape.

The loop captures the snapshot once. Later changes to the collection
cannot change the sequence of slots. Class handles still point to the
same instances. See `iteration <../../language/control-flow/Iteration.rst#collection-iteration>`__
and `ownership <../../language/ownership/Collections.rst>`__.

`Collections <index.rst>`__
