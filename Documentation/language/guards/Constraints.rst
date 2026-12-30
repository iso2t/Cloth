.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Numeric binding constraints
===========================

A **declaration guard** restricts the initial value and every later write
to a numeric local. Write the range between pipes after the name and
before ``=`` or ``:=``. For example, ``int health |0..=100| = 50;`` allows
values from 0 through 100. The upper bound in ``|0..4|`` is exclusive.

.. code-block:: text

   fn<int> setRetries(int requested) {
       int retries |0..4| = 2;
       retries = requested;
       return retries;
   }

``setRetries(3)`` returns 3. Calling ``setRetries(4)`` writes
``Cloth runtime error: binding constraint violated`` to standard error
and exits with status 1 before storing 4. Writing ``retries = 4;``
directly in the function gives the compile-time error ``C3144``, which
points to both the write and the guard.

Declaring a range
~~~~~~~~~~~~~~~~~

Whitespace around the pipes is optional. Both ``int n | 0..4 | = 2;`` and
``int n|0..4|=2;`` declare the same constraint. You can use bitwise OR inside
an endpoint, as in ``int flags |0..=(1 | 2)| = 1;``.

In older code, replace a binding option block with ``|range|``. Braces after
``=`` or ``:=`` introduce struct literals or deferred initializers.

Use one guard on a single, explicitly typed, non-nullable local initialized
at its declaration. It can be a signed or unsigned integer (including
``isize`` and ``usize``) or a ``float<16>``, ``float<32>`` or ``float<64>``.
In a generic function, the bounds use the local's concrete numeric type.

Supply a single range with constant endpoints or a `named range constant
<../bindings/Constants.rst>`_. The endpoints must have the local's exact
numeric type. Given ``const Range<int> VALUES = 13..16;``, the declaration
``int n |VALUES| = 14;`` allows 13, 14 and 15.

A local range variable, a runtime endpoint or an empty range gives
``C3143``. A list such as ``|0..4, 8..12|`` is invalid. To skip a write, use
an `assignment guard <Assignments.rst>`_. To filter a match arm, use a
`match guard <../control-flow/Patterns.rst>`_.

An inline range can use a constant in either endpoint, as in
``|0..=Limits.MAX|``. For a ``usize`` index into an enum's case
list, ``|0..Mode::values::size|`` excludes the length itself.
You can also write a power directly in either endpoint. For example,
``|(2.0 ** -2.0)..=(2.0 ** 3.0)|``
admits values from 0.25 through 8.0, including both endpoints.

Integer bounds must fit the type's width and signedness. Floating-point
bounds must be finite and round to the binding's precision. The lower
bound is inclusive. After conversion,
``low..high`` requires ``low < high``, while ``low..=high`` also allows
a single value. For example, at ``float<16>``, ``1.0..=1.0001`` admits
only 1.0. NaN and infinities fall outside every such interval.
See `Ranges and membership
<../operators/Membership.rst>`_.

Checking writes
~~~~~~~~~~~~~~~

Cloth checks the initializer for both mutable and immutable bindings. All
subsequent writes use the same bounds, including compound assignments, ``++``,
``--`` and writes from a deferred block. In a grouped assignment, each
destination checks its own value after arithmetic and conversion to the
destination type.

A `bit slice assignment <../operators/BitSlices.rst#writing-integer-and-floating-point-bits>`_
checks the whole number after replacing the selected bits. For example,
given ``int health |0..=100| = 50;``, writing ``health[7] = 1;`` would
produce 178, so Cloth reports ``C3144``. If the result depends on a
runtime value, Cloth checks it before storing it.

A mutable reference or pointer can update a constrained local. Each store
checks the range on the slot it designates, including inside a separately
compiled Cloth library. An address returned by a function keeps that range.

.. code-block:: text

   fn set(int& n) { n = 2; }
   fn reset(int& n) { n = 9; n = 1; }

   pub fn<int> main() {
       int n |0..3| = 1;
       set(n);
       return n;
   }

The function ``set`` can store 2 because ``n`` allows 0, 1 and 2. Replace
``set(n);`` with ``reset(n);`` and execution stops at ``n = 9;`` with
``binding constraint violated``. The later write of 1 never runs.

When you reassign a pointer, the next write through it uses the new
destination's bounds.

Querying the Constrained state
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A declaration guard activates the standard ``Constrained`` state for ``Number``.
Use ``is Constrained`` to test for it and ``::accepts(candidate)`` to test
a value without assigning it. A function that takes a ``Number`` can use
the same two operations.

.. code-block:: text

   fn<bool> allows(Number value, Number candidate) =
       value is Constrained && value::accepts(candidate);

   fn<bool> acceptsThree() {
       int<12> limit |0..=3| := 2;
       return limit is Constrained && limit::accepts(3)
           && allows(limit, 3 -> int<12>);
   }

``allows`` returns false for a plain number because the state test skips
the method call. ``acceptsThree()`` returns true. In ``limit::accepts(3)``,
the literal takes the receiver's ``int<12>`` type. Through a ``Number`` parameter,
the candidate must have the same concrete numeric type as the bounds,
including width and signedness. Calling ``allows(limit, 3)`` returns false
because the literal passed as ``Number`` has the default ``int`` type.

Given the mutable ``retries`` above, ``int plain = retries;`` copies the
current integer. ``plain is Constrained`` is false, and ``plain = 9;``
succeeds. Binding ``Number saved := retries;`` takes an immutable
snapshot of the value and its bounds. Passing or returning ``saved``
preserves both, even after ``retries`` changes.

`Guards <index.rst>`__
