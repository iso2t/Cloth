.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

State transitions
=================

Use ``object is Name`` to test membership. Enter a state with ``->``
and leave it with ``<-``. Each transition changes the named state on
the object and produces no value. All aliases see the change.

For a player with an integer track in ``Playing`` and a nullable
payload in ``Muted``, the following operations can run in sequence.

.. code-block:: text

   player -> Playing(41);
   player -> Muted(null);
   player -> Playing(7);
   player <- Muted;

After the second line, ``player is Playing && player is Muted`` is true.
The third line replaces the track and runs the ``Playing`` entry hook
again. ``Muted`` keeps its payload throughout that call. The last line
removes ``Muted`` and releases its payload. Leaving an absent state has no
effect. To switch between two mutually exclusive modes, explicitly leave
the old one and enter the new one.

Use a `state guard <../guards/States.rst>`_ to make a transition
conditional. See `Payloads <Payloads.rst>`_ for the meaning of ``null``
and `state methods <Methods.rst>`_ for the effect on dispatch.

`States <index.rst>`__
