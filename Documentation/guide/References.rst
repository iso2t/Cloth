.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Update a counter through a reference
====================================

You can also keep a badge counter as a plain integer in ``main``. How can a
helper update it for the next call? Write ``int&`` for the parameter type. The
``&`` makes the parameter a reference to the caller’s variable.

.. code-block:: text

   using std::console;

   fn<int> nextNumber(int& count) {
       count += 1;
       return count;
   }

   pub fn main() {
       int issued = 0;
       std::println(nextNumber(issued));
       std::println(nextNumber(issued));
       std::println(#"Issued: {issued}");
   }

Run ``shuttle run hello``. The lines are ``1``, ``2`` and ``Issued: 2``. Each
time you call ``nextNumber(issued)``, the name ``count`` refers to ``issued``
itself. Adding 1 to ``count`` changes the value you print at the end.

Try passing ``0`` to the first call instead of ``issued``. Cloth rejects
``nextNumber(0)`` with ``C3146``. A literal gives the helper nowhere to store
the new number.

Restore ``issued`` and remove the ``&`` from the declaration. Each call now
gets its own copy of ``issued``, which is still zero. Both calls print 1 and
the last line reads ``Issued: 0``.

See `reference parameters <../language/types/References.rst#reference-parameters>`__.

`Next — Open and close registration <States.rst>`__

`The Cloth guide <index.rst>`__
