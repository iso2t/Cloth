.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Queue, Stack and Deque
======================

Import ``std::collections``. A ``Queue<T>`` removes entries in arrival
order, a ``Stack<T>`` removes the newest first and a ``Deque<T>`` lets you
choose an end for each operation.

.. code-block:: text

   using std::collections;

   pub fn<int> main() {
       def queue = std::Queue<int>::new;
       queue.enqueue(40);
       queue.enqueue(2);
       return queue.dequeue() - queue.peek();
   }

The call to ``dequeue()`` removes 40. The call to ``peek()`` reads 2 and
leaves it in the queue. The difference is 38.

``Queue<T>``
   ``enqueue(T value)`` adds at the back. ``peek()`` reads the front.
   ``dequeue()`` removes and returns the front.
``Stack<T>``
   ``push(T value)`` adds at the top. ``peek()`` reads the top.
   ``pop()`` removes and returns the top.
``Deque<T>``
   ``pushFront(T value)`` and ``pushBack(T value)`` insert at either end.
   ``peekFront()`` and ``peekBack()`` read the corresponding entry.
   ``popFront()`` and ``popBack()`` remove and return it.
   ``snapshot()`` returns a ``Snapshot<T>`` from front to back.

All reads and removals return ``T``. On an empty collection they cause a
bounds error. Check ``isEmpty()`` for a boolean or ``size()`` for a ``usize``
count. ``clear()`` removes all entries. ``reserve(usize minimum)`` reserves
space without changing the count.

All three types define ``operator foreach()`` returning ``Snapshot<T>``.
A loop visits the `snapshot <Snapshot.rst>`__ from front to back for a
queue or deque and from top to bottom for a stack.
A read borrows a class instance. A removal can
`transfer its ownership <../../language/ownership/Collections.rst>`__.

`Collections <index.rst>`__
