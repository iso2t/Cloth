.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

State payloads
==============

A payload is the value associated with an active state. Its type is
the type argument in ``state<T>``. Inside the state, ``state`` names
that value and ``self`` names the host object.

For the `meter <index.rst>`_, ``meter -> Loaded(42);`` stores the
integer ``42``. Entering ``Loaded(false)`` is an error because the
declared payload type is ``int``. A ``state<void>`` carries no value.

Entry and re-entry
------------------

An ``init { ... }`` block runs each time the state is entered,
including when an entry replaces the current payload. A method that
is already running keeps its original payload until the method returns,
even if it leaves and re-enters the state.

Nullable payloads
-----------------

If ``Playing`` takes an ``int?`` payload, entering ``Playing(null)`` makes
``player is Playing`` true. Inside a ``Playing`` method, ``state`` then
holds ``null``. A ``Player?`` reference can itself hold ``null``. Check that
it holds an object before testing a state or calling a state method.

`States <index.rst>`__
