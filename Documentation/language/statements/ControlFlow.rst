.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Control flow
============

Conditionals
------------

An ``if`` tests a ``bool`` condition in parentheses. With one or more
``else if`` branches, Cloth tests the conditions in order and runs the
first branch whose condition is true. If all are false, the final
``else`` runs when present. A branch can be a single statement or a
braced block. A single statement keeps its own terminator, as in
``if (ready) start(); else stop();``. An ``else`` pairs with the nearest
unmatched ``if``. A statement such as ``if (n == 5) break;`` can omit ``else``.
You can also write ``break |n == 5|;`` with a `jump guard <#jump-guards>`_.

When an ``if`` supplies a value, give it an ``else`` branch. The last
expression in the selected branch supplies its result. A ``return``
inside a branch leaves the enclosing function immediately, even when
the conditional is part of a larger expression.

.. code-block:: text

   fn<int> choose(bool flag) { return if (flag) 42 else 7; }

An unbraced value arm supplies one expression. In
``pair(if (ready) 4 else 2, 3)``, the call always receives two arguments.
Use braced arms for multiple results, with a semicolon inside each arm.

.. code-block:: text

   fn<int, int> choosePair(bool ready) = if (ready) { 4, 3; } else { 2, 1; };

Only the selected branch is evaluated. A division in the other branch
is skipped, as in the `conditional expressions example
<../../../Compiler/Tests/Frontend/Driver/Inputs/conditional-values.co>`_.

Match expressions and statements
--------------------------------

Write ``...`` after the value to match. Cloth evaluates that subject once,
tries the arms from top to bottom and runs the first one whose pattern
and optional guard succeed. Execution leaves the match after that arm.
Every match must cover all possible inputs, even when used as a statement.
Start each arm with ``when``, separate its pattern and body with ``=``
and end it with a semicolon.

.. code-block:: text

   typedef<enum> Mode { pub Help, pub Version, pub Tree, pub Symbols, pub Check; }

   fn<string> describeMode(Mode mode, bool verbose) = mode... {
       when .Help |verbose| = "Detailed help";
       when .Help = "Help";
       when .Version = "Version";
       when |(.Tree, .Symbols, .Check) = "Frontend";
   };

Here the first arm checks ``verbose`` only for ``.Help``. If the guard is
false, the second arm handles that case. The last arm handles any of
three cases. Adding a case to ``Mode`` makes this match incomplete until
the new case is covered.

Naming the subject
~~~~~~~~~~~~~~~~~~

Put a name between ``...`` and the opening brace to use the captured
value in pattern operands, guards and arm bodies. This is useful when
the subject is a call. Here ``receive()`` runs once, even if several
guards read the packet.

.. code-block:: text

   typedef<struct> Packet { pub bool ready, pub int value; }
   fn<Packet?> receive() = {true, 42};

   fn<int> read() = receive()... packet {
       when null = return -1;
       when _ |!packet.ready| = 0;
       when _ = packet.value;
   };

The name is an immutable local. It comes into scope after Cloth evaluates
the subject and goes out of scope at the closing brace. A nested match
can use the same name. In ``(x + 1)... x { ... }``, the addition reads
the outer ``x``. The name inside the match holds the sum. Reassigning
the original variable leaves the captured value unchanged. A class
handle still refers to the same instance. The address of the local
cannot escape the match.

Here the unguarded ``null`` arm handles absence, so later arms can read
the fields of ``packet`` directly. Adding a guard to that arm would let
an absent packet reach the next arm. If the subject comes from a
stable variable, the pattern also narrows that variable until a write
invalidates the proof.

Patterns and guards
~~~~~~~~~~~~~~~~~~~

* A bare value must be a compatible constant. Write ``.Help``, ``Mode.Help``,
  a literal, or a named constant. Bare enum cases compare tags even if
  the enum overloads ``==``. A numeric range tests membership. For example,
  ``0..10`` excludes 10 and ``0..=10`` includes it.
* Write an operator before a runtime operand, as in ``== expected`` or
  ``< limit``. Explicit ``==``, ``!=``, ``===``, ``<``, ``<=``, ``>`` and ``>=``
  follow the usual comparison rules, including overload resolution.
* Use ``is`` for type, range and state tests. For example, ``is Player``
  checks the runtime type and ``is &(Playing, Muted)`` checks that both
  states are active.
* Use ``|(p, q)`` for any pattern and ``&(p, q)`` for all patterns. A
  group takes at least two patterns and can nest. Tests run left to right
  and stop as soon as the answer is known. An operator before a group
  applies to each member. Inside a group, ``&(>= low, < high)`` tests
  two different bounds.
* For a nullable subject, ``null`` matches absence. A pattern on the
  payload skips its comparison and any operand effects on absence.
  A successful test can narrow a stable binding in the guard and body.
  Writing to that binding can invalidate the proof.
* Write one or more conditions after the whole pattern, as in
  ``when .Help |verbose, level > 0| = "Detailed help";``. Cloth tests
  them from left to right only after the pattern matches. The first
  false result skips the remaining conditions and tries the next arm.
* A wildcard ``_`` matches any input, including ``null``. Write
  ``when _ |condition| = ...;`` to test just the guard. You can mix
  several guarded wildcards with other patterns. A false guard tries
  the next arm. The wildcard introduces no name.
* An unguarded ``when _ = ...;`` catches every remaining input and
  must be last. Use ``else`` with ``if``.

.. code-block:: text

   fn<int> sign(int? value) = value... {
       when null = -2;
       when < 0 = -1;
       when 0 = 0;
       when > 0 |value < 10| = value;
       when > 0 = 10;
   };

Spaces around and inside the guard pipes are optional. For example,
``when 0| ready |=1;`` and ``when 0 |ready| = 1;`` select the same arm.
A leading ``|(a, b)`` groups alternatives. An infix pipe in the pattern
can combine flags. See `Guard pipes and bitwise OR
<../expressions/Operators.rst#guard-pipes-and-bitwise-or>`_.

.. code-block:: text

   const int READ = 1;
   const int WRITE = 2;

   fn<string> permissions(int mask, bool verbose) = mask... {
       when READ | WRITE |verbose| = "Read and write";
       when READ|WRITE = "RW";
       when |(READ, WRITE) = "One permission";
       when _ = "Other";
   };

Arm bodies
~~~~~~~~~~

Use ``= expression;`` for a short arm or ``= { statements };`` for a
block. You can also write ``return``, ``break`` or ``continue`` directly
after ``=``. A ``return`` leaves the enclosing callable and can supply
multiple results, as in ``when null = return 0, false;``. A ``break`` or
``continue`` targets the nearest enclosing loop and requires a loop body.

In a value match, each arm that reaches the end must supply the same
number of compatible results. The last expression in a block supplies
its results. An arm that transfers control supplies no match results.
In the `calculator <../../../examples/calculator/README.rst>`_, the arms
for ``+``, ``-``, ``*`` and ``/`` supply the result of the calculation.
The ``when _`` arm returns from ``main`` with a usage error.

.. code-block:: text

   fn<int, int> pair(bool small) = small... {
       when true = 0, 10;
       when false = {
           def upper := 100;
           10, upper;
       };
   };

A field list such as ``when 0 = {0, 1};`` returns a struct literal.
Inside a block, end the result expression with its own semicolon, as in
``when 0 = { {0, 1}; };``.

A binding, ``return`` or expression-bodied function keeps its own final
semicolon. A standalone match ends at the closing brace. Write
``when _ = {};`` to explicitly do nothing for the remaining inputs. The
``continue`` and ``break`` below skip the binding and addition. The sum is 6.

.. code-block:: text

   fn<int> sum() {
       int total = 0;
       for (def i <- 0..10) {
           def add := i... n {
               when 0 = continue;
               when _ |n >= 4| = break;
               when _ = n;
           };
           total += add;
       }
       return total;
   }

Guard placement matters. In ``when _ |done| = break;``, a false guard
tries the next arm. In ``when _ = break |done|;``, the arm has already
been selected. A false `jump guard <#jump-guards>`_ continues after the
match. Use this second form in a statement match. A value match needs
a result on the path where the jump is skipped.

Exhaustiveness and reachability
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Only unguarded arms establish coverage. Even ``when _ |true| = ...;``
leaves the match incomplete on its own. For ``bool`` cover both values.
For an enum cover every case, including private ones. Use ``when _`` when
a case is inaccessible. For a nullable type also cover ``null``. An
``is T`` test that accepts every present value covers the whole payload.

For integers the checker combines constant comparisons and ranges across
the full signed or unsigned width. For instance, ``< 0``, ``0`` and ``> 0``
cover an ``int``. Character coverage includes every Unicode scalar value.
Runtime operands, overloaded comparisons and state tests cannot guarantee
coverage. String literals and floating-point comparisons need a fallback
such as ``when _``. In particular, neither ``< 0.0`` nor ``>= 0.0`` matches NaN.

Partial overlap is valid. After ``0``, the pattern ``0..10`` still handles
1 through 9. Reversing these arms makes ``0`` unreachable. The checker
reports invalid patterns (``C3153``), missing coverage (``C3154``) and
provably unreachable patterns or a redundant ``when _`` (``C3155``).
See the `executable matches
<../../../Compiler/Tests/Frontend/Driver/match-expressions.co>`_,
`result and control-flow examples
<../../../Compiler/Tests/Frontend/Driver/match-results.co>`_,
`named subject examples <../../../Compiler/Tests/Frontend/Driver/named-matches.co>`_ and
`diagnostic examples <../../../Compiler/Tests/Frontend/Semantic/match-diagnostics.test>`_.

While and do/while loops
------------------------

A ``while`` loop tests its condition before each iteration. A ``do``
loop starts its first iteration before testing the condition, then
repeats while it is true. Both forms take a ``bool`` condition in parentheses
and accept a single statement or a braced block. End the trailing condition
of a ``do`` loop with a semicolon. Use ``{}`` for an empty loop body.

.. code-block:: text

   int count = 0;
   while (false) count++;
   do { count++; } while (false);

The first loop leaves ``count`` at zero. The second increments it once.
A ``return`` from the body leaves the function immediately and skips the
next condition check. See the `while examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/while-loops.co>`_ and the
`do/while examples <../../../Compiler/Tests/Frontend/Driver/Inputs/do-while-loops.co>`_.

Loop guards
-----------

Put an optional guard immediately before the loop body.
It follows the closing ``)`` of a ``for`` or ``while`` header, or the
``do`` keyword. The body can be a block or a single statement. Both
``while (more) | ready | work();`` and ``while(more)|ready|work();``
apply the same filter.

Each time the loop would enter the body, Cloth checks the comma-separated
``bool`` conditions from left to right. The body runs if they all pass.
The first false result skips the remaining conditions and acts exactly
like ``continue``.

* A range loop runs its step, including any explicit counter update.
* An array or collection loop advances to the next captured element.
* A ``while`` loop checks its condition again. If the condition is false,
  the loop exits without evaluating the guard.
* A ``do`` loop checks its trailing ``while`` condition. The guard can skip
  the very first body execution.

The ``for`` binding is in scope in the guard. A successful null check
lets later conditions and the body read the payload of a stable nullable
binding.

.. code-block:: text

   fn<int> sumPositive(int?[] values) {
       int total = 0;
       for (int? n <- values) |n != null, n > 0| total += n;
       return total;
   }

Given ``[null, -1, 40, 2]``, this function returns 42. An empty array
skips both the guard and the body.

For ``while`` and ``do``, consider what advances the loop when the guard
fails. If only the body can change the condition or guard, the loop
can run forever. In this example the condition advances ``n`` on every
check, even when the guard skips the body.

.. code-block:: text

   fn<bool> advance(int& n) {
       n++;
       return n <= 5;
   }

   fn<int> sumEven() {
       int n = 0;
       int total = 0;
       while (advance(n)) |n % 2 == 0| total += n;
       return total;
   }

   fn<int> sumOdd() {
       int n = 0;
       int total = 0;
       do |n % 2 != 0| {
           total += n;
       } while (advance(n));
       return total;
   }

``sumEven()`` adds 2 and 4. In ``sumOdd()`` the guard first sees 0 and
skips straight to ``advance(n)``. The body then adds 1, 3, and 5.
See the `executable loop guards <../../../Compiler/Tests/Frontend/Driver/loop-guards.co>`_.

Integer ranges
--------------

Constructing a range evaluates its start and end once, from left to
right. ``start..end`` excludes the end and ``start..=end`` includes it.
The default loop step adds one. With reversed bounds it skips the body.
For a ``Range<T>``, the counter has type ``T``. Use ``def`` to infer it or
write the exact endpoint type. For example, a ``Range<int<8>>`` takes an
``int<8>`` counter. This rule also applies to floating-point ranges.

An explicit counter type supplies the width for literal endpoints.
For example, ``for (int<8> n <- (13..16))`` visits 13, 14, and 15.
The same width applies to literal ranges in the arms of an ``if``
expression or the fallback of ``?:``, with or without an explicit step.

.. code-block:: text

   int total = 0;
   for (int n <- 13..16) total += n;

The loop adds 13, 14, and 15. Using ``13..=15`` gives the same sum, 42.
See the `half-open example <../../../Compiler/Tests/Frontend/Driver/Inputs/integer-range-loop.co>`_
and the `inclusive example <../../../Compiler/Tests/Frontend/Driver/Inputs/inclusive-integer-range-loop.co>`_.

Each ``for`` loop declares its own counter. In ``for (def i <- 2..=n)``,
the first endpoint sets the starting value to 2. If ``n`` is 5, the loop
visits 2, 3, 4, and 5. If ``n`` is less than 2, the loop skips the body.
The `factorial function <../../../Compiler/Stdlib/StandardLibrary/src/std/math.co>`_
uses this behavior to return 1 for both 0 and 1.

A local captures both endpoints and whether the end is included. Each
loop over the local starts again at the captured start, even if a variable
used to compute an endpoint has since changed. In the `stored range example
<../../../Compiler/Tests/Frontend/Driver/Inputs/stored-integer-range-loop.co>`_,
``def numbers := 13..16`` gives a sum of 42. Changing the initializer to
``13..=16`` includes 16 and gives 58.

For a nullable range, check ``bounds != null`` before using it as a loop
source, or supply a fallback range with ``?:``. The loop evaluates its
source before it can test a loop guard. See
`Nullable values <../types/Types.rst#nullable-values>`_.

Explicit steps
~~~~~~~~~~~~~~

After a numeric range expression, a semicolon introduces an update of the
loop counter. For example, if ``bounds`` holds ``12..=16``, then
``for (int n <- bounds; n += 2)`` visits 12, 14, and 16. With
``using std::range;``, the call ``std::range(12, 16, inclusive = true)``
can supply the same loop bounds. The loop evaluates its source once before
iteration. See the `stored range step examples
<../../../Compiler/Tests/Frontend/Driver/stored-range-steps.co>`_.

A step updates only the loop counter. Put `grouped updates
<Bindings.rst#grouped-updates>`_ in the body. For example,
``for (int n <- 2..=16; n **= 2)`` visits 2, 4 and 16. Starting at 1
would leave the counter unchanged and trigger the progress check.

The step runs after the body, on ``continue``, or when a loop guard fails.
It uses the current counter value.
An empty range skips the step, as does a ``break`` or ``return`` from the body.

Each example adds the values it visits and returns 42.

.. list-table::
   :header-rows: 1

   * - Example
     - Range and step
     - Values visited
   * - `Increment <../../../Compiler/Tests/Frontend/Driver/Inputs/increment-integer-range-loop.co>`_
     - ``13..=15; n++``
     - 13, 14, 15
   * - `Decrement <../../../Compiler/Tests/Frontend/Driver/Inputs/decrement-integer-range-loop.co>`_
     - ``15..=13; n--``
     - 15, 14, 13
   * - `Addition <../../../Compiler/Tests/Frontend/Driver/Inputs/additive-integer-range-loop.co>`_
     - ``12..=16; n += 2``
     - 12, 14, 16
   * - `Subtraction <../../../Compiler/Tests/Frontend/Driver/Inputs/subtractive-integer-range-loop.co>`_
     - ``16..=12; n -= 2``
     - 16, 14, 12
   * - `Multiplication <../../../Compiler/Tests/Frontend/Driver/Inputs/multiplicative-integer-range-loop.co>`_
     - ``6..=24; n *= 2``
     - 6, 12, 24
   * - `Division <../../../Compiler/Tests/Frontend/Driver/Inputs/division-integer-range-loop.co>`_
     - ``24..=6; n /= 2``
     - 24, 12, 6
   * - `Remainder <../../../Compiler/Tests/Frontend/Driver/Inputs/remainder-integer-range-loop.co>`_
     - ``35..=7; n %= 14``
     - 35, 7 (the body breaks at 7)
   * - `Assignment <../../../Compiler/Tests/Frontend/Driver/Inputs/assignment-integer-range-loop.co>`_
     - ``32..=2; n = n / 4``
     - 32, 8, 2

With ``n--``, the half-open range ``15..13`` visits 15 and 14. An
explicit step can also point away from the written end. If the body
leaves the counter alone, ``3..=1; n++`` visits 3 once and
``1..=3; n--`` visits 1 once.

For a compound step, the loop reads the counter, evaluates the right
operand once, and then applies the operation. An operand context can
supply a numeric endpoint or step amount. The usual overflow checks
apply to built-in arithmetic on that amount. If a binary overload
computes the next counter, the loop uses its result just as it would
for an assignment. See the `range context examples
<../../../Compiler/Tests/Frontend/Driver/range-construction-context.co>`_.

Bitwise steps accept ``&=``, ``|=``, ``^=``, ``<<=``, and ``>>=``. For example,
``8..1; n >>= 1`` visits 8, 4, and 2. For
addition and subtraction, a signed step can change direction between
iterations. Subtracting a negative step moves the counter upward.
Division truncates toward zero. A nonzero remainder has the sign of the
counter. Both operations raise an integer division error for a zero
divisor or the minimum signed value with divisor ``-1``.

With ``n = expression``, the loop evaluates the expression once and uses
its value as the next counter. Arithmetic in that expression follows the
ordinary integer rules. Assigning ``n + 1`` at the signed maximum wraps
to the signed minimum. The loop continues if that value is in range.

Stopping conditions
~~~~~~~~~~~~~~~~~~~

The loop exits when the new counter leaves the captured bounds. Built-in
increment, decrement, addition, subtraction, and multiplication also end
the loop if the step would exceed the counter type's limits. With the counter unchanged
in the body, both the default step and ``n++`` visit ``usize::max..=usize::max``
once. A loop with ``n--`` visits ``usize::min..=usize::min`` once.

An update that leaves an in-range counter unchanged reports
``Cloth runtime error: range counter update made no progress``. In the
remainder example, taking one more step at 7 would produce 7 again.
Multiplication by zero can move a nonzero counter to zero. If zero is
in range, the body runs there and another multiplication leaves it unchanged.
For the runtime sources to link with these loops, see `Runtime dependencies
<../../compiler/driver/Objects.rst#runtime-dependencies>`_.

Floating-point ranges
---------------------

A floating-point range loop rounds the counter to its endpoint type at
each step. The default step adds one. An explicit step can be fractional
and can traverse the bounds in either direction.

.. code-block:: text

   int visits = 0;
   for (float n <- 0.0..=1.0; n += 0.25) visits++;

This loop visits 0.0, 0.25, 0.5, 0.75, and 1.0. Changing the bounds to
``0.0..1.0`` gives four visits. With a stored ``Range<float>``, the loop
reads the current endpoints and inclusion flag once, before the first iteration.

The endpoints and the right operand of an explicit step must be finite.
The loop exits when the rounded result of the update falls outside the
bounds, including when arithmetic on finite operands produces infinity
or NaN. If the result equals the current counter and would start another
iteration, the runtime reports ``range counter update made no progress``.
For example, adding one to 16777216.0 rounds back to 16777216.0 in a
``float<32>`` counter. See the `floating-point loop examples
<../../../Compiler/Tests/Frontend/Driver/float-range-loop.co>`_.

.. _fixed-size-array-iteration:

Array iteration
---------------

A ``for`` loop evaluates its array source once and visits the captured
elements in index order. An empty array skips the body. Each
iteration binds a writable copy of its element. Changing the source
array inside the loop leaves the captured values intact. ``continue``
advances to the next element.

.. code-block:: text

   int[2] digits := [4, 2];
   int result = 0;
   for (def digit <- digits) result = result * 10 + digit;

The loop reads 4 and then 2, leaving ``result`` equal to 42. See the
`array iteration example <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-iteration.co>`_.

For a growable array, the loop captures both the length and
the values. In the `growable array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/growable-array-traversal.co>`_,
the body clears its source on the first visit. It still visits 13, 14,
and 15 and returns their sum, 42. Appending during traversal also
leaves the set of captured elements unchanged.

For a rectangular array, ``for (def row <- rows)`` visits one row per
iteration. In the `row iteration example
<../../../Compiler/Tests/Frontend/Driver/Inputs/rectangular-array-iteration.co>`_,
the last cells hold 20 and 22. The loop adds them to get 42 and sets
``row[2] = 0`` on each visit. The source rows still hold 20 and 22.
A loop over ``int[2][0]`` visits two empty rows. A loop over
``int[0][3]`` skips the body.

For indexing and whole-array copies, see `Arrays <../types/Arrays.rst>`_.

Collection iteration
--------------------

A ``for`` loop calls the collection's ``operator foreach()`` once before
entering the body. The operator returns a ``Snapshot<T>`` whose entries
the loop visits in order. A ``List<T>`` captures its entries in list
order. Appending or removing an entry in the body leaves the captured
sequence intact.

A loop over a ``Queue<T>`` visits entries in dequeue order, from oldest
to newest, without consuming them. If the body enqueues, dequeues, or
clears the queue, the current loop still visits its original entries.
The next loop captures the updated queue.

A loop over a ``Deque<T>`` visits entries from front to back. A loop
over a ``Stack<T>`` visits entries from top to bottom, in ``pop()`` order.
Both loops leave the entries in place. Pushing or popping during either
loop leaves its snapshot intact.

A loop over a ``Set<T>`` visits the captured entries in insertion order.
Adding or removing values during the loop affects the next traversal.

A loop over a ``Map<K, V>`` captures key-value pairs in insertion order.
Use ``for (def entry <- map)`` and read ``entry.key`` and ``entry.value``.
Updating a value keeps its position. Removing a key and inserting it
again places it last. Changes made during the loop appear in the next
snapshot. See the `Map iteration example <../../../Compiler/Tests/Frontend/Driver/stdlib-map.co>`_.

.. code-block:: text

   using std::collections;

   fn<int> sumPresent(std::List<int?> values) {
       int total = 0;
       for (int? value <- values) |value != null| total += value;
       return total;
   }

For a ``List<int>``, ``for (def value <- values)`` infers ``int``.
For a ``List<int?>``, the binding needs the explicit ``int?`` shown above.
The `loop guard <#loop-guards>`_ skips absent entries, so the body can
read ``value`` as an ``int``. The `sum example
<../../../Compiler/Tests/Frontend/Semantic/Inputs/collection/sum-present.co>`_
computes the same total by adding ``value ?: 0`` on every iteration.

Each iteration binds a writable copy of the element. Reassigning that
binding leaves the collection entry alone. When the elements are class
references, the copies refer to the same objects. The snapshot of a
standard collection does not keep those objects alive. If the loop
clears the collection, accessing an instance it just destroyed fails
the lifetime check. See `standard collection ownership
<../objects/Ownership.rst#standard-collections>`_.

To allow iteration outside the declaring type, give the collection a
``pub operator foreach() -> Snapshot<T>``. The operator takes no
parameters. Import ``Snapshot`` from ``std::collections`` in
the configured standard library. To build a snapshot in traversal order,
see the `custom collection example <../../../Compiler/Tests/Frontend/Driver/Inputs/stdlib-collections.co>`_.

For the loop sources accepted by ``--emit-object``, see the `object-file
guide <../../compiler/driver/Objects.rst#loop-sources>`_.

Break and continue
------------------

``break`` exits the innermost loop whose body contains the jump.
Execution resumes after that loop, skipping any remaining step or
condition check. ``continue`` skips the rest of the current iteration.
In both ``while`` and ``do`` loops it goes straight to the condition.
A range loop runs its step. An array or collection loop advances to the
next captured element.

Both jumps require an enclosing loop body. A jump inside a loop guard
targets the guarded loop. A jump in a nested loop's condition or
iteration source targets the surrounding loop. For example,
a ``break`` in the trailing condition of an inner ``do`` loop exits the
outer loop. See the examples of `jumps in loop conditions
<../../../Compiler/Tests/Frontend/Driver/Inputs/loop-jumps.co>`_ and `jumps in array
iteration sources <../../../Compiler/Tests/Frontend/Driver/Inputs/fixed-array-iteration-values.co>`_.

Scalar operators evaluate their operands in source order. If an operand
executes ``break``, ``continue``, ``return``, or a call to ``std::exit``,
earlier side effects are preserved. Execution skips the remaining operands
and the enclosing operation. See the `operand examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/operand-exits.co>`_.

Jump guards
-----------

Put the guard before the semicolon of a ``return``, ``break`` or
``continue`` statement. The jump takes effect only if every condition
passes. The first false result skips any remaining tests and falls
through to the next statement. Earlier effects remain.

.. code-block:: text

   fn<int> divide(int? divisor) {
       return 84 / divisor |divisor != null, divisor != 0|;
       return 0;
   }

The guard runs **before** the return expression. For ``null`` or zero,
``divide`` skips the division and returns 0. For 2, the null check lets
the expression read the integer payload and the function returns 42.
With multiple results, the guard covers the entire result list.
``return low(), high() |ready, valid|;`` calls neither function if either
check fails. In a function with no results, write ``return |done|;``.
For the same syntax on writes, transitions and standalone state method
calls, see `Assignment guards <Bindings.rst#assignment-guards>`_ and
`State guards <../objects/States.rst#state-guards>`_.

.. code-block:: text

   fn<int> sumUntilNegative(int?[] values) {
       int total = 0;
       for (int? n <- values) {
           continue |n == null|;
           break |n < 0|;
           total += n;
       }
       return total;
   }

Given ``[null, 40, 2, -1, 3]``, the loop skips the missing value, adds 40
and 2, then stops at -1. When the ``continue`` guard fails, the following
statements know that ``n`` is present. When the ``break`` guard fails,
execution reaches the addition in the same iteration.

Spaces around and inside the pipes are optional. In both
``return a | b |enabled|;`` and ``return a|b| enabled |;``, the first
pipe combines the values and the last pair guards the return.
A jump such as ``break |ready, done || cancelled|;`` has two conditions.

The usual jump rules still apply. A guarded ``break`` or ``continue``
requires an enclosing loop even when the guard is always false. If a
guarded ``return`` can fall through, a function that declares results must
still supply them on every path that reaches the end. See the
`executable examples <../../../Compiler/Tests/Frontend/Driver/jump-guards.co>`_
and `checking examples <../../../Compiler/Tests/Frontend/Semantic/jump-guard-cases.test>`_.
