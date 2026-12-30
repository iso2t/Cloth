.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Function and method preconditions
=================================

Write one or more **preconditions** after the parameters of a ``fn`` or
``mt``. Cloth checks them from left to right on every entry, including
recursive calls. The body runs only when all of them pass.

.. code-block:: text

   fn<int> divide(int a, int b) |b != 0| = a / b;

   fn<int> read(int[] values, usize index)
       |index < values::size| {
       return values[index];
   }

   fn<int> unwrap(int? value) |value != null| = value;

   typedef<class> Account {
       pub def<int> balance = 100;
       pub mt withdraw(int amount) |amount > 0, amount <= balance| {
           balance -= amount;
       }
   }

The call ``divide(84, 2)`` returns 42. For ``divide(84, 0)``, the compiler can
prove the guard false and reports ``C3157``. If the divisor is known only at
runtime, a zero divisor produces ``C5001`` on standard error and the program
exits with status 1 before the division. The `diagnostic
<../../compiler/driver/Diagnostics.rst#failed-preconditions>`_ points to the
condition and, when available, the call site.

This check runs in every build, including for methods with no result. With a
balance of 100, ``withdraw(150)`` fails precondition 2 of 2. The diagnostic
highlights ``amount <= balance``.

Use an `assignment guard <Assignments.rst>`_
if skipping a write is an expected outcome. For example,
``balance -= amount |amount > 0, amount <= balance|;`` leaves the
balance alone when the test fails and continues with the next statement.
To enforce a rule such as ``balance >= 0`` across every method and direct
write, put a `type guard <Invariants.rst>`_
on ``Account``.

Writing the condition
~~~~~~~~~~~~~~~~~~~~~

* Each condition must produce a non-nullable ``bool``. Use a
  `comma-separated list <index.rst#writing-conditions>`_
  for independent checks. Spaces around and inside the pipes are optional.
  Both ``fn<int> twice(int n) | n > 0 | = n * 2;`` and
  ``fn<int> twice(int n)|n > 0|=n * 2;`` have the same meaning.
  An interface or state prototype can end in ``|;``.
* All parameters are in scope. Methods can use ``self`` and accessible
  fields. A state implementation can read its ``state`` payload. Body
  locals are unavailable. The guard can call helpers with side effects.
  It cannot contain ``return``, ``break`` or ``continue``.
* A successful check establishes facts for later checks and the body.
  In ``|value != null, value > 0|``, the comparison can read the integer
  payload. A write through a reference or a call that changes a field
  can invalidate a previous null check.
* An entry check applies once. A parameter can change later. For
  example, ``fn drain(int n) |n > 0| { while (n > 0) n--; }`` can finish
  with ``n`` equal to zero. To check every write to a numeric local, use
  a `declaration guard <Constraints.rst>`_.
  To test a parameter against a range, write ``|n : 0..=100|``.

Call order and inheritance
~~~~~~~~~~~~~~~~~~~~~~~~~~

Cloth chooses the overload from the arguments. A failed guard cannot select
another overload.

Cloth evaluates the receiver and explicit arguments in written order, then
supplies omitted defaults in parameter order and assembles any variadic
array. After dispatch, the selected function or method checks each
precondition once. The first failure skips the remaining checks and the
body. Any side effects up to and including the failed check still occur.

The compiler checks direct calls using known arguments and defaults.
Calls to user functions in the guard run at entry. So do tests of a
boxed value's dynamic type, such as ``n is int`` for a ``Number`` parameter.
A stored function value checks the guard of its current target. Generic
callables check their guard with the selected type arguments.

.. code-block:: text

   typedef<interface> Reader {
       pub mt<int> read(int? n) |n != null|;
   }

   typedef<class> Meter : Reader {
       pub mt<int> read(int? value) = value;
   }

The original interface or virtual method owns the preconditions.
Implementations inherit the list by parameter position, even if they rename
a parameter. Here ``value`` is present inside ``Meter.read``. An
implementation cannot add a guard to an unguarded requirement or
replace a guard. Two inheritance paths can share the same declaration.
Independent guarded contracts for the same slot conflict. Declare a
guard shared by several states on the host's `state method prototype
<../states/Methods.rst>`_.

Guards apply to Cloth functions and methods with braced or equals
bodies, including interface defaults. Constructors, destructors,
operators, ``interop<C>`` bindings and intrinsic bindings have no
signature guard.

`Guards <index.rst>`__
