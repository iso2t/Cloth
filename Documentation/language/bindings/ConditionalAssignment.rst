.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Conditional assignment
======================

A conditional assignment reads the current value first. If the condition
fails, Cloth skips both the right side and the write.

* ``ok &&= check();`` calls ``check`` only when ``ok`` is true.
* ``found ||= search();`` calls ``search`` only when ``found`` is false.
* ``name ?:= defaultName();`` calls ``defaultName`` only when ``name``
  is absent. A present ``false``, zero or empty string keeps its value.

For ``&&=`` and ``||=``, both sides must have type ``bool``. For ``?:=`` the
destination must be nullable and the replacement must be assignable to it.
Only ``null`` triggers the assignment. You cannot overload these operators.

.. code-block:: text

   fn<int> fallback(int& calls) {
       calls++;
       return 20;
   }

   pub fn<int> main() {
       int? a, b = null;
       int calls = 0;
       a, b ?:= fallback(calls);
       a, b ?:= fallback(calls);
       return a + b + calls;
   }

Both ``a`` and ``b`` start out absent. The first assignment calls ``fallback``
once and writes 20 to both variables. The second skips the call because both
already have values. The result is ``20 + 20 + 1``, or 41.

A call that returns several results also runs only once if any destination
needs a replacement. Cloth cleans up the unused results as usual.

With separate expressions, as in ``a, b ?:= first(), second();``, Cloth
decides which calls to make before it runs either one. Even if ``first``
changes ``b``, that change cannot affect whether ``second`` runs. A discard
always skips its own expression.

For an indexed destination, Cloth calls the getter to make the decision. It
calls the setter only if it writes a new value. A false trailing `assignment
guard <../guards/Assignments.rst>`_ skips the entire group, including the
getters.

After ``count ?:= 0;`` a local ``count`` is present, so ``count++;`` is
valid. A nullable replacement, a guard that can skip the write or an
intervening change through an alias can leave a value absent. In those
cases, check for ``null`` before using the payload.

`Bindings <index.rst>`__
