.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

OwningList
==========

Import ``std::collections``. Every entry in ``std::OwningList<T>`` owns a class instance.
Pass a constructor, an owning result or an explicit move to ``append``.
Use an ordinary `List <List.rst>`_ when you want to store
visitors too.

.. code-block:: text

   using std::collections;
   using std::memory;

   typedef<class> Item(pub def<int> value);

   pub fn<int> main() {
       def first := std::OwningList<Item>::new;
       def second := std::OwningList<Item>::new;
       def item := Item::new(40);
       def view := item;
       first.append(std::move(item));
       first.append(Item::new(7));
       second.append(first.removeAt(0));
       first.clear();
       view.value += 2;
       return second[0].value;
   }

The move consumes ``item``, but ``view`` can still reach the same instance as
it moves from ``first`` to ``second``. Clearing ``first`` destroys only the
item with value 7. The write through ``view`` changes ``second[0].value`` from
40 to 42.

The element bound is ``T: Object``. ``size()`` returns a ``usize``.
``get(usize index)``, ``list[index]`` and ``removeAt(usize index)``
return ``T`` and require ``index < list.size()``.

Reading and inserting
---------------------

Both ``list.get(i)`` and ``list[i]`` give you checked visitors. A loop calls
``operator foreach()`` to capture a `snapshot <Snapshot.rst>`__ of type
``Snapshot<T>``. Each entry is a visitor in list order. You can write a
mutable field through a visitor.

Passing a named handle to ``append``, including one obtained from the list,
produces ``C3138``. If the compiler knows which call acquired the instance, it
marks that call too. When a function or conditional could return either an
owner or a visitor, the runtime checks the result before insertion.

A visitor can point back to a parent. Ownership cannot form a cycle,
even through a chain of class fields, arrays, structs, lists and state
payloads. For example, a child cannot take ownership of a list that
already owns it. Cloth rejects known list cycles during checking and
checks the parent chain at runtime for dynamic transfers.

Removing entries
----------------

The call ``removeAt(i)`` transfers ownership to the result. Assign it to a
local, pass it to another owner or discard it to destroy the instance at the
end of the statement.

Calling ``clear()`` detaches the entries before running destructors in list
order. A destructor cannot mutate the list during cleanup. Once ``clear()``
returns, you can reuse the list. Leaving the list's scope destroys any
remaining entries in the same order.

`Collections <index.rst>`__
