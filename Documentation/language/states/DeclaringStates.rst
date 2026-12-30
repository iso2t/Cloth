.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

State declarations
==================

Define a state inside its class with ``state<Payload> Name { ... }``. For an
empty state, write ``state<void> Ready;``.

The shorter declaration ``state Ready;`` attaches a state defined elsewhere. A
separate definition names its host with ``for``, as in
``typedef<state<void>> Ready for Lamp;``. A class can attach a state declared
for an interface it implements.

To export a separate state from its file, put ``pub`` before ``typedef`` or
place the definition in a file-level `public block
<../names/Visibility.rst#public-declaration-blocks>`_. The class controls
the visibility of its own ``state Name;`` attachment.

A class can attach several states. The declaration makes a state
available on instances of that class. The `initial state <InitialStates.rst>`_
and later `transitions <Transitions.rst>`_ determine when it is active.

See the `meter example <index.rst>`_ for an inline ``Idle`` state and
a separate ``Loaded`` definition.

On a primitive numeric local, a `declaration guard
<../guards/Constraints.rst>`_ activates the
standard ``Constrained`` state for ``Number`` and makes ``::accepts``
available. See `Querying the Constrained state
<../guards/Constraints.rst#querying-the-constrained-state>`_.

`States <index.rst>`__
