.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Object and borrow lifetimes
===========================

An object's lifetime begins with construction and ends when its
owner releases it. A `reference <../types/References.rst>`_ to a binding
follows the storage slot, while an alias to a class instance follows that
particular instance.

Temporary instances
-------------------

If no owner takes a new instance, Cloth destroys it at the end of the
statement. This includes an instance used only as a method receiver.
Passing a new instance directly to a function gives its value parameter
ownership. The function cleans up its parameters in reverse declaration
order when it returns.

.. code-block:: text

   using std::console;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   fn show(Item a, Item b) { std::println(100 + a.id + b.id); }

   pub fn<int> main() {
       Item::new(1);
       show(Item::new(2), Item::new(3));
       std::println(4);
       return 0;
   }

The first statement discards item 1, so its destructor prints ``1``
immediately. The call to ``show`` prints ``105``. Both parameters own their
items, so their destructors print ``3`` and ``2`` in reverse parameter order.
Only then does ``main`` print ``4``.

Discarding an owned function result destroys it at the end of the statement.
Discarding an alias leaves its owner in place. An ``if`` or ``while``
condition releases its temporaries after the test, before entering the body.

Borrowed storage
----------------

A pointer or reference to a local cannot outlive that local. Borrowing a
field ties access to the lifetime of the captured object. Borrowing an
array element also depends on whether the array still has that element at
the same location. See `Array elements <../arrays/Borrowing.rst#borrowing-growable-array-elements>`_.

For a borrowed result, see `Returning a reference
<../types/References.rst#returning-a-borrowed-reference>`_ or
`Returning a pointer <../types/Pointers.rst#returning-a-borrowed-pointer>`_.

`Ownership <index.rst>`__
