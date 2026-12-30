.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Array and collection iteration
==============================

Use ``for (def item <- items)`` to visit the elements of an array
or a collection. A `range loop <For.rst>`_ uses the same header but
selects counter values from numeric bounds.

Array iteration
---------------

A ``for`` loop evaluates its array source once and visits the captured
elements in index order. An empty array skips the body. Each
iteration binds a writable copy of its element. Changing the source
array inside the loop leaves the captured values intact. ``continue``
advances to the next element.

.. code-block:: text

   int[2] digits := [4, 2];
   int result = 0;
   for (def digit <- digits) result = result * 10 + digit;

The loop reads 4 and then 2, leaving ``result`` equal to 42.

If the loop body appends to a growable array, the new elements wait until the
next traversal. Even clearing the array leaves the current loop's values
intact. In the `growable array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-traversal.co>`_,
the first iteration clears the array, yet the loop still visits 13, 14 and 15.

For a rectangular array, ``for (def row <- rows)`` takes a copy of each row.
In the `row iteration example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array-iteration.co>`_,
setting ``row[2] = 0`` changes only that copy. The original cells still hold
20 and 22.

The outer dimension determines how often the body runs. A loop over
``int[2][0]`` visits two empty rows. A loop over ``int[0][3]`` skips the
body.

For indexing and whole-array copies, see `Arrays <../arrays/index.rst>`_.

Collection iteration
--------------------

Before the first iteration, ``for`` calls the collection's
``operator foreach()`` once. The resulting ``Snapshot<T>`` fixes the sequence
of entries for this loop. Adding, removing or replacing entries affects the
next traversal. Iteration itself leaves the collection intact.

* ``List<T>`` visits entries in list order.
* ``Queue<T>`` visits the oldest entry first, in dequeue order.
* ``Deque<T>`` visits entries from front to back.
* ``Stack<T>`` visits entries from top to bottom, in ``pop()`` order.
* ``Set<T>`` visits values in insertion order.
* ``Map<K, V>`` visits pairs in key insertion order. In ``for (def entry <-
  map)``, read ``entry.key`` and ``entry.value``. Updating a value keeps its
  position. Removing a key and inserting it again places it last.

For a list of nullable integers, a guard lets you add just the numbers.

.. code-block:: text

   using std::collections;

   fn<int> sumPresent(std::List<int?> values) {
       int total = 0;
       for (int? value <- values) |value != null| total += value;
       return total;
   }

For a ``List<int>``, ``for (def value <- values)`` infers ``int``.
For a ``List<int?>``, the binding needs the explicit ``int?`` shown above.
The `loop guard <../guards/Loops.rst>`_ skips absent entries, so the body can
read ``value`` as an ``int``. The `sum example
<../../../Compiler/Tests/Frontend/Semantic/Inputs/collection/sum-present.co>`_
computes the same total by adding ``value ?: 0`` on every iteration.

Each iteration gives you a writable copy of the entry. Reassigning the loop
variable leaves the entry unchanged.

A copy of a class reference still points to the same object. The snapshot
doesn't keep that object alive. If clearing the collection destroys the
object, the next access through the copy fails the lifetime check. See
`standard collection ownership <../ownership/Collections.rst>`_.

To allow iteration outside the declaring type, give the collection a
``pub operator foreach() -> Snapshot<T>``. The operator takes no
parameters. Import ``Snapshot`` from ``std::collections`` in
the configured standard library. See `building a snapshot <../../stdlib/collections/Snapshot.rst>`__ for a complete example.

`Control flow <index.rst>`__
