.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Classes
=======

A class defines a type whose instances have an identity. Use
``typedef<class>`` followed by the name, an optional parameter list,
and the class body. Each header parameter declares a
`field <../objects/Fields.rst>`_.

.. code-block:: text

   typedef<class> Counter(pub def<int> value ?: 0) {
       pub mt advance() { value++; }
   }

   pub fn<int> main() {
       def counter := Counter::new();
       def other := counter;
       other.advance();
       return counter.value;
   }

After ``other.advance()``, ``counter.value`` is 1. Both names refer to the
same counter. For how long it stays alive, see the `ownership rules
<../ownership/index.rst>`_.

A class can extend one base class and implement several
`interfaces <Interfaces.rst>`_. List them after a colon following
the header. Use ``final typedef<class>`` to prevent subclassing.
See `Inheritance <../objects/Inheritance.rst>`_.

States and lifetime
-------------------

The built-in ``Object`` starts with an empty set of states. A class can
choose one named ``default`` or inherit its base class's choice. Its
instances can enter and leave additional states independently.

.. code-block:: text

   typedef<class> Player(pub int id) {
       pub Player() : (1) {}
       pub state<int> ::track();
       pub state<int> Playing { mt<int> track() = state; }
       pub state<void> Muted;
   }

   pub fn<int> main() {
       Player player := Player::new();
       Player controls := player;
       return 1 |player is Playing|;
       controls -> Playing(42);
       controls -> Muted;
       return 2 |!(player is Playing && player is Muted)|;
       player <- Muted;
       int result := player::track();
       return result;
   }

The new player has ID 1 and no track. Through ``controls``, the program starts
track 42 and mutes the player. Both states are now active. Leaving ``Muted``
through ``player`` leaves ``Playing`` active, so ``player::track()`` still
returns 42. See `Initial state <../states/InitialStates.rst>`_ for inherited
defaults.

Declare a destructor as ``~Name { ... }`` inside the class. Cloth
releases owned fields after the `destructor chain
<../ownership/Destruction.rst>`_ finishes. See also
`Class invariants <../guards/Invariants.rst>`_.

`Declarations <index.rst>`__
