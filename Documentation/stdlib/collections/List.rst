.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

List
====

``std::List<T>`` stores elements in index order. Import ``std::collections``
and use ``append(T value)`` to add an element at the end.

.. code-block:: text

   using std::collections;

   pub fn<int> main() {
       def scores = std::List<int>::new;
       scores.append(40);
       scores.insert(0, 7);
       scores[1] += 2;
       scores.removeAt(0);
       return scores[0];
   }

The program returns 42. Inserting 7 moves 40 to index 1. Removing
index 0 shifts the updated value back to the front.

``get(usize index)`` and ``set(usize index, T value)``
   Read an element as ``T`` or replace it. ``list[i]`` and
   ``list[i] = value`` call the corresponding operators.
``insert(usize index, T value)`` and ``removeAt(usize index)``
   Insert before an element or remove and return a ``T``. Insertion
   also accepts ``index == size()``. Other accesses require an index
   below ``size()``. Invalid indices cause a bounds error.
``size()``, ``reserve(usize minimum)`` and ``clear()``
   Read the length as ``usize``, reserve capacity without changing
   the length, or remove all entries.
``copy()`` and ``toArray()``
   Return a new ``List<T>`` or a ``T[]`` with the current values.
   A list may hold arrays of different shapes. Conversion to an array
   requires a `rectangular result <../../language/arrays/Multidimensional.rst>`__.

At the start of a loop, ``operator foreach()`` returns a
``Snapshot<T>`` in index order. Changes to the list leave that
`snapshot <Snapshot.rst>`__ unchanged.
For class instances, reading and copying create aliases. See
`ownership in collections <../../language/ownership/Collections.rst>`__.

`Collections <index.rst>`__
