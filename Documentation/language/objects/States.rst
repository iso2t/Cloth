.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Named states
============

A class instance can have zero, one, or several active named states.
Each state has its own payload and can supply method bodies. The meter
below starts in ``Idle``. Entering ``Loaded`` adds a reading of 42.
Both ``meter is Idle`` and ``meter is Loaded`` then hold for this meter.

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
body. Inside it, ``state`` is the integer supplied on entry. See the
`meter example <../../../Compiler/Tests/Frontend/Semantic/Inputs/dispatch/meter.co>`_.

Declaring and attaching states
------------------------------

Use ``state<Payload> Name { ... }`` to define a state inside a class.
For an empty definition, write ``state<void> Ready;``. Use ``state Ready;``
to attach a separate definition with that name. A separate state
names its host with ``for``, as in ``typedef<state<void>> Ready for Lamp;``.
A state declared for an interface can be
attached to classes that implement it. To export a separate state from
its file, put ``pub`` before ``typedef`` or place the definition in a
file-level `public block <../source/Visibility.rst#public-declaration-blocks>`_.
The class controls the visibility of its own ``state Name;`` attachment.

On a primitive numeric local, a `declaration guard
<../statements/Bindings.rst#numeric-binding-constraints>`_ activates the
standard ``Constrained`` state for ``Number`` and makes ``::accepts``
available. See `Querying the Constrained state
<../statements/Bindings.rst#querying-the-constrained-state>`_.

Initial state
-------------

A class may mark at most one state it defines or attaches as ``default``.
Construction uses the nearest such default in the class hierarchy. A
subclass that adds states inherits its base class's choice unless it
selects its own default. If no class selects one, the object starts with
no active state. Its fields and ordinary methods are available, and a test
for any visible state it supports is false.

A default with a non-``void`` payload needs an initial value. For example,
to start the meter with a reading of 1, move ``default`` from ``Idle`` to the
attachment and write ``pub default(1) state Loaded;``. The default seeds
the initial set. Constructors and entry hooks can enter or leave states
before ``new`` returns. Leaving the default later can make the set empty.

In the `native example <../../../Compiler/Tests/Frontend/Driver/Inputs/object-initial-state.co>`_,
``Player`` declares ``Playing`` and starts empty. Its subclass ``Radio``
selects ``Tuned`` as its default. ``PortableRadio`` adds ``Scanning`` and
inherits that default. ``PortableRadio::new()`` enters ``Tuned`` with its
station value of 19. The field initializer inherited from ``Radio`` sees
``self is Tuned`` as true. The base constructor also enters ``Receiving``.
Both states are active, and the ``Tuned`` entry hook prints ``19`` once.
``MutedRadio`` chooses its own ``Muted`` default and its entry hook prints
``muted``.

Run the `driver test <../../../Compiler/Tests/Frontend/Driver/method-dispatch.test>`_
from the repository root. On Windows with MinGW, use ``mingw32-make``.

.. code-block:: console

   make test-file CASE=Compiler/Tests/Frontend/Driver/method-dispatch.test

Transitions and payloads
------------------------

Use ``is`` to test membership and the two arrows to change it. Each arrow
acts on the named state and produces no value.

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

Inside a state, ``self`` refers to the host. You can use its accessible
fields by name. The ``init { ... }`` block runs each time the state is entered.

A running state method keeps its original payload. In the
`native state example <../../../Compiler/Tests/Frontend/Driver/Inputs/state-dispatch.co>`_,
``finish()`` leaves ``Recording``, enters ``Ready``, then reads both
elements of its original array.

The payload must match the declared type. Changing the transition in
``load`` to ``alias -> Loaded(false)`` produces ``C3129`` because
``Loaded`` requires an ``int``. See the `rejected transition
<../../../Compiler/Tests/Frontend/Semantic/Inputs/dispatch/wrong_payload.co>`_.

If ``Playing`` takes an ``int?`` payload, entering ``Playing(null)`` makes
``player is Playing`` true. Inside a ``Playing`` method, ``state`` then
holds ``null``. A ``Player?`` reference can itself hold ``null``. Check that
it holds an object before testing a state or calling a state method.

State methods
-------------

The host declaration ``pub state<int> ::reading();`` gives the method's
name and return type. A state provides its body with ``mt<int> reading()``.
A call written ``meter::reading()`` uses the one active state that
implements the selected method signature. Any number of other states
can be active. Ordinary class methods use the dot in ``meter.method()``.

Cloth evaluates the receiver and the call's arguments, including omitted
defaults, before selecting the body. An argument can enter or leave a
state through an alias, and the call sees the resulting set.

A `method precondition <../expressions/Calls.rst#function-and-method-guards>`_
runs after this selection. A state method with its own contract can
check its payload in the guard. For a method shared by several states,
write the guard on the host prototype, as in
``pub state<int> ::read(int? n) |n != null|;``. Every implementation
inherits it. A false precondition terminates the program. A trailing
`state guard <#state-guards>`_ on the call can skip it before evaluating
the receiver or arguments.

Cloth reports ``C3130`` at ``track`` if it can prove that ``player`` is
empty when it reaches ``player::track()``. The same code diagnoses a set
whose active states all omit the method. See the
`empty receiver <../../../Compiler/Tests/Frontend/Semantic/invalid-empty-state.co>`_
and `missing state method <../../../Compiler/Tests/Frontend/Semantic/invalid-active-state.co>`_ diagnostics.

If two active states implement the same signature, name the state in
the call. For example, with both ``Playing`` and ``Muted`` active,
``player::Playing::status()`` and ``player::Muted::status()`` each run
the named state's body with its own payload. A qualified call requires
that state to be active. An unqualified ``player::status()`` is ambiguous
even if one state was entered more recently. See the
`native player example <../../../Compiler/Tests/Frontend/Driver/Inputs/active-states.co>`_
and the `compile-time ambiguity diagnostic <../../../Compiler/Tests/Frontend/Semantic/ambiguous-active-states.co>`_.

Cloth reports a provable ambiguity or inactive qualified call as
``C3130``. If membership depends on runtime data, a missing implementation
reports ``Cloth runtime error: method is unavailable in the active state``.
Multiple matching states report
``Cloth runtime error: method is ambiguous across active states``.
Both runtime errors exit with status 1.

State guards
------------

Put the guard immediately before the semicolon of a state transition
or a state method call. Cloth checks each ``bool`` condition in order
before evaluating the receiver. The first false result skips the
remaining conditions and the entire operation. Earlier effects remain.

.. code-block:: text

   typedef<class> Accumulator {
       pub def<int> total = 0;
       pub state<int> Pending {
           pub mt add() { total += state; }
       }
   }

   fn update(Accumulator counter, int? amount, bool clear) {
       counter -> Pending(amount) |amount != null, amount > 0|;
       counter::Pending::add() |counter is Pending|;
       counter <- Pending |clear|;
   }

On a new accumulator, ``update(counter, 21, false)`` adds 21 and leaves
``Pending`` active. Next, ``update(counter, null, true)`` skips entry,
adds the saved 21 again, then leaves ``Pending``. The total is 42.
Repeating that second call skips the addition because ``Pending`` is absent.

A `class guard <../types/Declarations.rst#struct-and-class-guards>`_ can
relate an active state to the host's fields. Entry checks the resulting
host after its ``init`` hook finishes. Exit checks it after the state is
removed. A skipped transition never starts that work.

* A skipped entry leaves the current payload intact. Cloth skips the
  payload expression and the ``init`` hook. A skipped exit keeps the
  state active if it was already active.
* A skipped call evaluates no arguments or defaults and performs no
  runtime dispatch. Both ``counter::add()`` and ``counter::Pending::add()``
  accept guards. When the guard succeeds, the usual rules for active
  states and ambiguous calls apply.
* A guard can establish that a nullable receiver or payload is present.
  Here ``amount != null`` lets both the second check and the transition
  read an ``int``.
  The compiler still checks the operation, including payload types,
  method signatures and statically known dispatch errors.

Use commas inside one pair of pipes. Spaces are optional, as in
``counter <- Pending|clear,counter is Pending|;``. A condition can use
``&&`` or ``||``.
Standalone conversions like ``n -> int`` and namespace calls like
``std::println(n)`` cannot take a state guard.

A standalone guarded call discards its result. To keep the previous
value when the state is inactive, use an
`assignment guard <../statements/Bindings.rst#assignment-guards>`_ as in
``value = meter::reading() |meter is Loaded|;``. To supply a fallback,
use an `if expression <../statements/ControlFlow.rst#conditionals>`_ or
a `jump guard <../statements/ControlFlow.rst#jump-guards>`_ such as
``return meter::reading() |meter is Loaded|;`` followed by a fallback.
See the `executable state guards <../../../Compiler/Tests/Frontend/Driver/state-guards.co>`_
and `checking examples <../../../Compiler/Tests/Frontend/Semantic/state-guard-cases.test>`_.
