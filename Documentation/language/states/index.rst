.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Named states
============

A class instance can have several active states at once, or none at all. Each
state can hold a value and supply methods. The meter below starts in ``Idle``.
Entering ``Loaded`` adds a reading of 42 and leaves ``Idle`` active. Both
``meter is Idle`` and ``meter is Loaded`` are now true.

.. code-block:: text

   pub typedef<class> Meter {
       pub state<int> ::reading();
       pub default state<void> Idle {}
       pub state Loaded;
   }

   pub typedef<state<int>> Loaded for Meter {
       mt<int> reading() = state;
   }

   fn<int> load(Meter meter) {
       def alias = meter;
       alias -> Loaded(42);
       return meter::reading();
   }

In ``load``, ``alias`` and ``meter`` refer to the same instance. Only
``Loaded`` supplies ``reading()``, so the call through ``meter`` uses that
body. Inside it, ``state`` is the integer supplied on entry.

Defining states
---------------

* `State declarations and attachments <DeclaringStates.rst>`__
* `Initial states and inherited defaults <InitialStates.rst>`__

Using states
------------

* `Entering, leaving and testing a state <Transitions.rst>`__
* `State payloads and entry hooks <Payloads.rst>`__
* `Calling a state method <Methods.rst>`__
* `Conditional state operations <../guards/States.rst>`__

`Language reference <../index.rst>`__
