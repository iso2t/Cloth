.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Inheritance
===========

A class can have one base class. Write the base class after the
header, separated by a colon. A derived instance provides the members
of its base class subject to their `visibility
<../names/Visibility.rst#member-visibility>`_.

.. code-block:: text

   typedef<class> Base {
       pub virtual mt<int> read() = 1;
       pub mt<int> read(int n) = n + 1;
   }

   typedef<class> Derived : Base {
       pub override mt<int> read() = 2;
   }

With ``def d := Derived::new();``, ``d.read()`` returns ``2`` and
``d.read(5)`` returns ``6``. Overriding one signature leaves the other
overload available. A class declared with ``final`` cannot be a base
class.

Interfaces can supply additional method requirements and default bodies.
See `Method dispatch <Dispatch.rst>`_, `constructor order
<Construction.rst>`_ and `inherited initial states
<../states/InitialStates.rst>`_.

`Objects <index.rst>`__
