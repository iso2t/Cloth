.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Passing ownership
=================

How you pass an instance determines who destroys it. A function that takes
ownership destroys the instance before returning unless it returns that
instance or passes ownership on.

.. code-block:: text

   using std::console;
   using std::memory;

   typedef<class> Item(pub int id) {
       pub ~Item { std::println(id); }
   }

   fn<int> read(Item value) = value.id;

   pub fn<int> main() {
       def child := Item::new(7);
       std::println(read(child) + 10);
       std::println(read(std::move(child)) + 20);
       std::println(read(Item::new(42)) + 100);
       return 0;
   }

* ``read(child)`` borrows the instance. The caller prints ``17`` and can
  still use ``child``.
* ``read(std::move(child))`` transfers ownership. The destructor prints
  ``7`` before the caller gets the result and prints ``27``.
* ``read(Item::new(42))`` gives the parameter a fresh instance. Again the
  destructor runs first, so the last two lines are ``42`` and ``142``.

A function can return an owned parameter directly or use
``std::move(value)`` to pass it to another function, field or element. If
the function moves its parameter and you pass a plain alias directly, Cloth
reports ``C3161``. Any aliases that survive the instance become invalid when
it dies.

The same rule applies to factory results, ``if`` expressions, match expressions
and default arguments. An owned result passes to the parameter. An alias
stays borrowed. When the result could be either, Cloth checks ownership
at runtime if the function tries to move the parameter.

The checker follows the incoming instance through the function. If the
function first replaces the parameter with a new instance, moving the
replacement imposes no requirement on the original argument.

Consider ``fn take(bool yes, Item x) { if (yes) std::move(x); }``. Given
a named instance ``item``, the call ``take(false, item)`` is valid because
the move cannot run. Both ``take(true, item)`` and ``take(flag, item)``
require ownership when the value of ``flag`` is unknown. To give up the
owner, write ``take(flag, std::move(item))``. This transfers ownership
even when ``flag`` is false. The parameter then destroys the instance
on return.

Passing a named handle through a helper still counts as a read.
If ``relay`` returns its argument unchanged, ``take(true, relay(item))``
reports ``C3161``. Write ``relay(std::move(item))`` to supply ownership
through the helper. An alias to the original instance remains usable
until the instance is destroyed. Access after a call that definitely
destroys it reports ``C3092``. When destruction depends on the path taken,
the runtime checks the access.

Arguments evaluate in written order, followed by any defaults. If a
later argument exits the call early, the caller cleans up the pending
instances.

Arrays and structs
------------------

For arrays and structs, ``consume(items)`` gives the parameter independent
storage and aliases to the class instances inside. In
``consume(std::move(items))``, the parameter takes the value and its owned
instances. It can forward either value with ``std::move``. The caller
cleans up a pending move if a later argument exits before dispatch.
See `Moving arrays and structs
<AggregateOwnership.rst#moving-arrays-and-structs>`_.

`Ownership <index.rst>`__
