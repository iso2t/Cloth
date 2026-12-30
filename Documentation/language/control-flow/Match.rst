.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Match expressions and statements
================================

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

The unguarded ``null`` arm handles every absent packet. Later arms can
therefore read ``packet``'s fields directly. A guard on that first arm could
let an absent packet through. If the subject is a stable variable, the pattern
narrows that variable too, until a write could change it.

See `Patterns <Patterns.rst>`_ for the values a pattern can match
and when an arm counts towards coverage.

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
been selected. A false `jump guard <../guards/Jumps.rst>`_ continues after the
match. Use this second form in a statement match. A value match needs
a result on the path where the jump is skipped.

`Control flow <index.rst>`__
