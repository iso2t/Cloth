.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Map and MapEntry
================

A ``std::Map<K, V>`` stores one value of type ``V`` for each key of type
``K``. Import ``std::collections`` to create one. A new map is empty.

The result of ``get(K key)`` has type ``V?``. A missing key returns ``null``.
If the map can store ``null`` as a value, use ``containsKey(K key)`` to tell
the two cases apart.

.. code-block:: text

   using std::collections;

   fn<bool> pendingScore() {
       def scores = std::Map<string, int?>::new;
       scores.set("Ada", null);
       bool pending = scores.containsKey("Ada") && scores.get("Ada") == null;
       return pending;
   }

The function returns true. Ada has an entry, but her score is pending. Without
the ``set`` call, ``get`` would still return ``null`` and ``containsKey``
would return false.

Adding and removing entries
---------------------------

The call ``set(K key, V value)`` scans entries using the key's ``==``. A new key
goes at the end. An equal key replaces only the value, keeping the original
key and its position. Only ``K`` needs to support equality.

For the ``Point`` and ``UserKey`` types in the
`operator guide <../../language/operators/Equality.rst#default-equality>`_,
setting keys ``{7, 1}`` and ``{7, 2}`` creates two entries in
``Map<Point, string>``. In ``Map<UserKey, string>``, the same calls update
one entry because both keys have ID 7.

``set(K key, V value)`` accepts ownership of each argument independently.
See `ownership in collections <../../language/ownership/Collections.rst>`__.

The methods ``containsKey(K key)``, ``remove(K key)`` and ``isEmpty()`` return
``bool``. A removal returns true only if it removed an entry. Use ``size()``
for the number of entries as a ``usize`` and ``clear()`` to remove them all.

Reading all entries
-------------------

A loop calls ``operator foreach()`` to capture a ``Snapshot<MapEntry<K, V>>``
in insertion order. Removing a key and inserting it again moves it to the end.
Use ``getEntries()`` for an array of the current pairs, ``MapEntry<K, V>[]``.
Each pair exposes ``K key`` and ``V value``.

`Collections <index.rst>`__
