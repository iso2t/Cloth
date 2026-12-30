.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Initial states
==============

A class may mark at most one state it defines or attaches as ``default``.
Construction uses the nearest such default in the class hierarchy. A
subclass that adds states inherits its base class's choice unless it
selects its own default. If no class selects one, the object starts with
no active state. Its fields and ordinary methods are available, and a test
for any visible state it supports is false.

A default with a non-``void`` payload needs an initial value. For
the `meter <index.rst>`_ to start with a reading of 1, remove ``default``
from ``Idle`` and write ``pub default(1) state Loaded;``. Construction
starts with that state active. Constructors and entry hooks can enter or
leave states before ``new`` returns.

Inheritance
-----------

If ``Radio`` selects ``Tuned`` and ``PortableRadio`` extends ``Radio``
without choosing a default, both start in ``Tuned``. Field initializers
and the base constructor can observe that state. If the base constructor
enters ``Receiving``, the new radio has both states. A subclass that
declares its own default replaces the inherited choice.

Leaving the initial state can leave the object with no active states.
Cloth does not restore the default automatically.

`States <index.rst>`__
