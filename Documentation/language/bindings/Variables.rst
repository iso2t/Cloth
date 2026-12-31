.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Local bindings
==============

A local binding gives a value a name inside a function or block. Write the
type before the name, or use ``def`` to infer it. Choose ``=`` if you want to
assign another value later and ``:=`` to keep the binding fixed.
With an explicit type, you can use its
`default value <../expressions/Defaults.rst>`__ as the initializer.

.. code-block:: text

   pub fn<int> main() {
       int source = 42;
       def saved := source;
       source = 7;
       return saved;
   }

The program returns 42. The declaration copies the integer into ``saved``, so
updating ``source`` has no effect on it.

You can also `store a function <../functions/FunctionValues.rst>`__. For
class instances, see `local owners <../ownership/Owners.rst#local-owners>`__
for the difference between creating an instance and copying a handle.

Receiving several results
-------------------------

A single declaration can bind several names. Use one initializer for all the
names, a separate expression for each name, or one call that returns several
results. The choice of ``=`` or ``:=`` applies to the whole group.

.. code-block:: text

   fn<int, int> limits() = 1, 4;

   fn<int> span() {
       int low, high := limits();
       return high - low;
   }

   fn example() {
       int x, y = 0;
       int width, height, float scale = 1920, 1080, 1.0;
       int first, ?second, third = 1, null, 3;
       def name, enabled, int retries, limit := "Cloth", true, 0, 3;
       _, y = limits();
   }

In ``span``, ``limits()`` returns 1 and 4. The declaration binds them to
``low`` and ``high``, so ``span()`` returns 3. In ``example``, the shared
initializer ``0`` runs once and initializes both ``x`` and ``y``.

With separate initializers, Cloth evaluates them from left to right before
it introduces any of the new names. Each expression in a list must produce
one value. Use a multiple-result call on its own. A discard ``_`` counts as
a position but introduces no name.

An explicit type applies to the following names until the next type or
``def``. Each name inherits the whole type, including signedness, width,
type arguments, dimensions and nullability. A discard leaves the inherited
type unchanged.

The prefix ``?`` makes just ``second`` nullable. In ``int? a, b = null;``
both names are nullable. In ``int[] data, ?backup = [1], null;``,
``backup`` has type ``int[]?``. Applying ``?`` to a name that already
inherits a nullable type leaves that type unchanged.

After ``def`` each name receives its own type. See
`Local type inference <../types/Inference.rst>`_ for nullable values
and shared numeric literals.

Local storage and ownership
---------------------------

When an owner goes out of scope, Cloth releases the resources it owns. A
return or move can transfer that responsibility. Copying a class handle
creates an alias. See `Automatic cleanup
<../ownership/Destruction.rst#automatic-cleanup>`_.

Moving an array or struct leaves any references to its original storage
pointing there. For example, what happens to ``first`` when the program moves
``values`` into ``result``?

.. code-block:: text

   using std::memory;

   fn<int> moved() {
       int[] values = [41];
       int& first = values[0];
       int[] result = std::move(values);
       result[0]++;
       if (first != 41) return 1;
       return result[0];
   }

The function returns 42. Incrementing ``result[0]`` leaves ``first`` at 41.
The reference still points to the original element while its storage lives.
Without a reference, Cloth can reuse the buffer.

Pass a reference or pointer to update a caller’s scalar in place. Use
``std::move`` to transfer a class instance, array or struct. Using the
consumed binding again causes ``C3161``. See `moving a value
<../../stdlib/memory/index.rst>`__.

`Bindings <index.rst>`__
