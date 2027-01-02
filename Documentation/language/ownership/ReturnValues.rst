.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Returning ownership
===================

Returning an owned instance hands it to the caller. Returning an alias
to an instance owned by the caller leaves that owner in place. A factory
can construct a result directly or move a parameter into the result.

.. code-block:: text

   using std::memory;

   typedef<class> Item(pub int value);
   fn<Item> choose(bool keep, Item item) {
       if (keep) return std::move(item);
       return Item::new(42);
   }

When ``keep`` is true, the caller receives the original item. When it's false,
``choose`` releases the owned parameter and the caller gets a new item with
value 42. Either way, the caller can bind the result, pass it on or let it
expire at the end of the statement. The same rules apply to recursive calls
and conditional results.

Returning an alias to an instance owned by a local transfers that
instance to the caller. The binding that originally owned it no longer
destroys it on scope exit. See `Local owners <Owners.rst#local-owners>`_.

Several results can refer to one instance. Suppose ``duplicate`` returns
its parameter twice. In ``def a, b := duplicate(std::move(item));``,
``a`` receives the owner and ``b`` is an alias. In
``def _, b := duplicate(std::move(item));``, ``b`` can receive the owner.
The same identity rule applies when the caller supplies the same
instance through two different arguments. The source of the owner can
be a different argument from the one named in the return expression.
An ``if`` or match expression keeps the positions separate. If one arm
returns an owner in a position and another returns an alias there, the
runtime checks a move when either arm could have run.

A getter can return the instance in a particular field or collection
element. If a box owns its child, destroying the box can invalidate a
handle obtained from that field. If the box holds an alias to an
external owner, destroying the box leaves the child alive. Clearing
an owning list through a helper has the same effect as clearing it
directly when the checker can follow the list and the clear is definite.

A function that puts a new instance in a caller's box and returns the
field gives the caller an alias. The box keeps the owner even if the
caller discards that result. Conversely, a function can save a handle
to a child, take the child out of the box into a local owner, and return
the saved handle. That return can transfer ownership to the caller.

Suppose a function receives an owned box and a second handle to its
child. If it returns that handle as it releases the box, the result can
take ownership of the child. If it returns a different item, the child
dies with the box. Discarding or replacing the only possible owner leaves
the child dead in either case.

If the function returns the child only when ``keep`` is true and the
caller discards that result under the same condition, the compiler
rejects a later read through the old handle. On one path the call
destroyed the child. On the other the caller did. If another result
could still own the child, the runtime checks the read.

For a virtual, interface or state call, a guarantee must hold for all
possible implementations. If one returns a new instance and another
returns a field alias, a move from the result still needs runtime
validation. Use `--print-ownership
<../../compiler/driver/Inspection.rst#inspect-ownership>`__ to see what
the compiler inferred for a definition.

`Ownership <index.rst>`__
