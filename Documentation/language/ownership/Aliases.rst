.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Aliases
=======

An alias gives access to the same class instance as its owner. Changes
to the instance through either handle are visible through both. Moving
the owner keeps the instance alive. Destroying it invalidates every alias.

Use after destruction
---------------------

A copy of a handle can outlive the instance. In this example the compiler
reports ``C3092`` at ``alias.value`` and marks the call to ``list.clear()``.

.. code-block:: text

   using std::collections;
   using std::memory;

   typedef<class> Item(pub int value);
   fn<int> read(Item item) {
       def alias := item;
       def list := std::OwningList<Item>::new;
       list.append(std::move(item));
       list.clear();
       return alias.value;
   }

To keep the integer, read it into a local before clearing the list.

Changes during a call
---------------------

In ``alias.read(consume(std::move(owner)))``, the call to ``consume`` can
destroy the object that ``read`` is about to use. Cloth checks the receiver
again after evaluating the arguments. A field assignment also checks the
receiver when the right-hand side can invalidate it.

A reference or pointer to a field follows the lifetime of the captured
object. When the compiler cannot prove whether it is still alive, Cloth
checks the handle before accessing the field. Reusing the storage for a
new object changes the generation, so the old handle stays invalid.

`Ownership <index.rst>`__
