.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Assignment guards
=================

To make a write conditional, put one or more ``bool`` conditions before the
semicolon. Cloth checks them from left to right **before either side** of
the assignment. The first false result skips any remaining conditions and
the entire assignment. Effects of earlier checks remain in place.

.. code-block:: text

   fn<int> setHealth(int? next) {
       int health |0..=100| = 40;
       health = next |next != null, health::accepts(next)|;
       return health;
   }

   fn<int> spread(int low, int high) {
       low, high = high, low |low > high|;
       return high - low;
   }

The `declaration guard <Constraints.rst>`_ on ``health`` sets the range for
every write. The trailing guard on ``health = next`` controls just this one
assignment.

If ``next`` is null, Cloth skips both the call to ``health::accepts`` and the
write. Otherwise ``::accepts`` checks the integer against the range. That
explains why ``setHealth(42)`` returns 42 while ``setHealth(null)`` and
``setHealth(101)`` both leave the original 40 in place. Declarations still
require an initializer, and ``:=`` still declares an immutable binding.

In ``spread``, the guard covers the entire swap. The same rule applies
to calls returning several results, including ``_, high = limits() |ready|;``.
If ``ready`` is false, Cloth skips the call.

A write to a field also has to preserve any `struct or class guard
<Invariants.rst>`_. The assignment guard
runs before the write. The type guard checks the stored value after
each uninterrupted group of direct writes.

Guarding an update
------------------

When assigning to a bit slice, the guard runs before Cloth selects the
containing number. In this example, ``enabled`` controls both function calls.

.. code-block:: text

   words[index(trace, 1)][3..0] = produce(trace, 2) |enabled|;

When ``enabled`` is false, neither call runs. Otherwise Cloth calls
``index`` once and checks the array bounds before calling ``produce`` once.
If the array moves during ``produce``, Cloth uses the saved index in the
new storage. If the element has disappeared, the write fails its bounds
check. The write replaces only the low four bits of the current element.
If the right side exits the enclosing function, the write never runs.

Compound assignments and standalone updates also accept a guard.
For example, ``items[index()] += amount() |ready|;`` skips both calls,
the index checks and the write when ``ready`` is false. When it is true,
the ordinary evaluation order and runtime checks apply. The same rule
applies to ``count++ |ready|;`` and ``count-- |ready|;``. The counter step
inside a ``for`` header has its own `step syntax <../control-flow/For.rst#explicit-steps>`_.

Spaces around and inside the pipes are optional. In
``flags|=a|b|enabled, ready|;``, both checks apply to the entire update.
See `Guard pipes and bitwise OR
<index.rst#writing-conditions>`_.

The compiler still checks the assignment even for ``|false|``. Writing to
an immutable binding, assigning the wrong type or storing a constant
that violates a declared range or type guard remains an error.

`Guards <index.rst>`__
