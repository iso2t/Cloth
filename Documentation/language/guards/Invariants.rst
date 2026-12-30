.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type invariants
===============

An **invariant** is a guard on a struct or class. It states which
combinations of fields and active states are valid. For example, the lower
bound of an interval must stay at or below the upper bound. How can you
change ``{1, 3}`` to ``{40, 42}`` without breaking that rule?

.. code-block:: text

   typedef<struct> Bounds |low >= 0, low <= high| {
       pub int low, pub int high;

       pub mt reset(int a, int b) |a <= b| {
           low, high = a, b;
       }
   }

   pub fn<int> main() {
       Bounds range = {1, 3};
       range.reset(40, 42);
       return range.high;
   }

The `method guard <Preconditions.rst>`_ checks ``a <= b`` on entry. Multiple
assignment then changes both fields before the type guard checks the new
pair, ``{40, 42}``. The program returns 42.

Splitting the assignment into ``low = a;`` followed by ``high = b;`` would
fail at the first write. The intermediate pair ``{40, 3}`` violates
``low <= high``.

Writing a type guard
~~~~~~~~~~~~~~~~~~~~

Place the invariant after the complete header, including any type
parameters, class fields and parents. Separate independent conditions
with commas inside one pair of pipes. Spaces around and inside the pipes
are optional. A bodyless declaration can end in ``|;``, as in
``typedef<class> Count(int n)| n >= 0 |;``. Enums and interfaces cannot
declare type guards.

.. code-block:: text

   typedef<struct> Buffer<T> |items::size <= limit| {
       pub T[] items, pub usize limit;
   }

   typedef<class> Account(pub def<int> balance) |balance >= 0|;
   typedef<class> Savings(int initial) : Account(initial) |balance >= 10|;

   typedef<class> Meter |!(self is Ready) || count > 0| {
       pub def<int> count = 0;
       pub state<int> Ready {
           init { count = state; }
       }
   }

Every condition must produce a non-nullable ``bool``. Fields are in scope
even when declared below the guard. Use bare names or ``self.field``,
accessible inherited fields, constants, built-in operations, nested
value fields and state tests on ``self``. For example, ``items::size``
reads the current length. In ``|items::size > 0, items[0] > 0|`` the
first check protects the second from indexing an empty array.

Cloth checks each list from left to right and stops at the first
failure. Keep every condition free of side effects. Calls, overloaded
operators, formatting (including ``::str``), construction, writes,
jumps and borrowing or dereferencing storage are invalid here.
A guard can test a stored class handle for null or identity. It cannot
depend on another object's fields or active states, which can change
without a write to this value.

When Cloth checks the invariant
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

* A struct literal is checked once all its fields are initialized. A
  class is checked when the outermost ``::new`` finishes, after base
  construction, field initialization, default state setup and any
  delegating constructor body. A constructor can repair an intermediate
  value. Destruction does not check the dying object's guard.
* A single field write or array mutation checks the affected value
  immediately. Multiple assignment and `grouped updates
  <../bindings/MultipleAssignment.rst#grouped-updates>`_ check each affected
  owner once after an uninterrupted sequence of direct stores. Before a
  setter, mutating operator or destructor runs, Cloth finishes pending
  checks. A skipped setter leaves the group intact. Methods follow the
  same rules. Reads and copies need no new check.
* A write through a reference or pointer still checks the original
  owner. For a nested value, Cloth checks the innermost affected struct
  first and works outwards. An invalid inner value fails first.
* A class inherits its base guards. Cloth completes each base list
  before checking the derived list, even through a base handle. Writing
  5 to the balance of a ``Savings`` object violates the ``Savings`` guard
  even if the variable holding the handle has type ``Account``.
* A transition checks the host after entry and its ``init`` hook or after
  exit. In ``Meter``, the hook has time to set ``count`` before the guard
  reads it. A false `state guard <States.rst>`_
  or `assignment guard <Assignments.rst>`_
  skips the operation and its check.

Cloth reports ``C3159`` when it can prove a violation at compile time.
Otherwise a failed check reports ``C5002`` on standard error, highlights
the operation and the failing condition, and exits with status 1 in every
build. For ``Bounds``, the pair ``{40, 3}`` fails invariant 2 of 2.
There is no rollback. See `invariant diagnostics
<../../compiler/driver/Diagnostics.rst#failed-type-invariants>`_.

`Guards <index.rst>`__
