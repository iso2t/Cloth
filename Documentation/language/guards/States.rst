.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Guards on state operations
==========================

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

A `class guard <Invariants.rst>`_ can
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
`assignment guard <Assignments.rst>`_ as in
``value = meter::reading() |meter is Loaded|;``. To supply a fallback,
use an `if expression <../control-flow/Conditionals.rst>`_ or
a `jump guard <Jumps.rst>`_ such as
``return meter::reading() |meter is Loaded|;`` followed by a fallback.

`Guards <index.rst>`__
