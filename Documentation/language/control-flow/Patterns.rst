.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Patterns and guards
===================

The pattern after ``when`` decides which values of the `match subject
<Match.rst>`_ an arm can handle. A guard adds a condition. Cloth tries the
arms in source order until both the pattern and the guard succeed.

Pattern forms
-------------

* A bare value must be a compatible constant. Write ``.Help``, ``Mode.Help``,
  a literal, or a named constant. Bare enum cases compare tags even if
  the enum overloads ``==``. A numeric range tests membership. For example,
  ``0..10`` excludes 10 and ``0..=10`` includes it.
* For a `variant <../declarations/Variants.rst>`__, write a case pattern
  such as ``.Click(x, _)`` or ``.Quit``. Each field position accepts a name,
  ``_``, a compatible literal or a nested case pattern. Use a separate arm
  for each payload pattern. Fieldless cases can share a group such as
  ``|(.Quit, .Pause)``.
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

For a nullable subject, ``null`` matches absence. When the subject is
absent, a pattern on the payload skips the comparison and its operands. A
successful test can make the payload available in the guard and body until a
write could change it.

The wildcard ``_`` matches any value, including ``null``, without introducing
a name. Write ``when _ |condition| = ...;`` to test just the guard. An
unguarded ``when _ = ...;`` handles every remaining input and must come last.

Payload patterns
----------------

Fields follow declaration order. Every binding in a pattern must have
a distinct name. The bindings are immutable and visible only in the
arm's guard and body. In ``.Ok(.Integer(n))``, the guard can read ``n``
after both cases match. Use ``.Ok(.Integer(0))`` to test for zero directly.
Bare patterns use built-in tests. An explicit comparison such as
``when == .Ok(.Integer(0))`` uses ordinary value equality.

You can test numbers, characters, strings, booleans and enum cases in
field positions. For a nullable field, ``null`` matches absence and a
literal or nested case requires presence. A name binds the whole field,
including its nullable type. See the
`nested example <../declarations/Variants.rst#nested-patterns>`__.

Guards
------

Put one or more conditions after the whole pattern, as in ``when .Help
|verbose, level > 0| = "Detailed help";``. Once the pattern matches, Cloth
tests the conditions from left to right. The first false result skips the
remaining conditions and tries the next arm.

.. code-block:: text

   fn<int> sign(int? value) = value... {
       when null = -2;
       when < 0 = -1;
       when 0 = 0;
       when > 0 |value < 10| = value;
       when > 0 = 10;
   };

For ``value`` equal to 12, the first ``> 0`` pattern matches but its guard
fails. The next arm returns 10. For 7, the guard succeeds and the function
returns 7.

Spaces around and inside the guard pipes are optional. For example,
``when 0| ready |=1;`` and ``when 0 |ready| = 1;`` select the same arm. A
leading ``|(a, b)`` groups alternatives. A pipe between two values can combine
flags. See `Guard pipes and bitwise OR
<../guards/index.rst#writing-conditions>`_.

.. code-block:: text

   const int READ = 1;
   const int WRITE = 2;

   fn<string> permissions(int mask, bool verbose) = mask... {
       when READ | WRITE |verbose| = "Read and write";
       when READ|WRITE = "RW";
       when |(READ, WRITE) = "One permission";
       when _ = "Other";
   };

Exhaustiveness and reachability
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Only unguarded arms establish coverage. Even ``when _ |true| = ...;``
leaves the match incomplete on its own. For ``bool`` cover both values.
For an enum or a variant cover every case, including private ones.
Use ``when _`` when a case is inaccessible. A pattern such as
``.Integer(_)`` covers every payload of that case. Multiple arms can cover
a case together. For example, ``.Pair(true, _)`` and ``.Pair(false, _)``
cover a pair whose first field is a ``bool``. In contrast, ``.Pair(true, _)``
and ``.Pair(_, false)`` leave ``.Pair(false, true)`` uncovered.
For a nullable type also cover ``null``. An ``is T`` test that accepts every
present value covers the whole payload.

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

`Control flow <index.rst>`__
