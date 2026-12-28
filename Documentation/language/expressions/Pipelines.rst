.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Pipeline expressions
====================

Use ``|>`` to pass one value to the next operation. In ``x |> f(10, _)``,
``f`` receives ``x`` as its second argument. Each operation after ``|>``
is a *stage*. Give each stage exactly one value placeholder, ``_``.

For a multiline pipeline, put the input before the opening brace and
start each stage with ``|>``.

.. code-block:: text

   using std::console;
   using std::format;

   pub fn main() {
       string name = std::input("What is your name?\n") ?: "guest";

       name {
           |> std::format("Hello, %s!", _)
           |> std::println(_)
       };
   }

With input ``Ada``, the first stage formats ``Hello, Ada!`` and the second
prints it. At end of input the `greeting program
<../../../Compiler/Tests/Frontend/Driver/pipeline-braces.co>`_ uses ``guest``.

The braces are optional. Both ``x { |> f(_) |> g(_) }`` and
``x |> f(_) |> g(_)`` pass the result of ``f`` to ``g``. Inside the braces,
write one or more stages without semicolons between them. The semicolon
after ``}`` ends the whole statement. A pipeline can also supply a value
inside a larger expression.

This function converts a byte to an integer, scales it and limits the
result.

.. code-block:: text

   fn<int> scale(int offset, int sample, int gain ?: 2) = (sample - offset) * gain;

   fn<int> level(unsigned int<8> raw, bool strict) =
       raw {
           |> _ -> int
           |> scale(10, _, gain = 2)
           |> _... n {
               when < 0 = 0;
               when > 100 |strict| = 100;
               when _ = n;
           }
       };

``level(5, true)`` returns 0 and ``level(40, true)`` returns 60.
With input 80 the scaled value is 140.
The guarded arm caps it at 100 when ``strict`` is true. Otherwise the
last arm returns 140. In ``_... n`` the placeholder supplies the
`match subject <../statements/ControlFlow.rst#naming-the-subject>`_ and
``n`` names its value. The ``_`` in ``when _`` is a wildcard.
See the `runnable example <../../../Compiler/Tests/Frontend/Driver/pipeline.co>`_.

Where to put the placeholder
----------------------------

* **Call argument.** Use a whole positional or named argument, as in
  ``scale(10, _)`` or ``scale(sample = _, offset = 10)``. Both use the
  default gain. Methods, constructors such as ``Item::new(_)``, qualified
  functions and stored functions follow their usual `calling rules
  <Calls.rst#binding-arguments>`_.
* **Method receiver.** Write ``meter |> _.tick(6)``. For a
  `state method <../objects/States.rst#state-methods>`_, both
  ``meter |> _::Loaded::read(2)`` and ``2 |> meter::Loaded::read(_)``
  require the ``Loaded`` state to be active at the call. Earlier stages
  can change which methods are available.
* **Conversion.** Write ``bits |> _ -> int<16>``. The usual
  `conversion rules <Operators.rst#numeric-conversions>`_ apply.
  A state transition cannot serve as a conversion stage.
* **Match subject.** Start the stage with ``_...``. Name the subject
  when a guard or arm needs to read it, as in ``level`` above.

Each nested pipeline has its own placeholder. In
``x |> pair(y |> double(_), _)``, ``double`` receives ``y`` and ``pair``
receives ``x`` as its second argument. In ``keep<_>(_)`` the first
underscore requests `type inference <../types/Generics.rst#arguments-and-inference>`_.
Only the second receives a value.

Cloth reports ``C2015`` for an unsupported stage such as ``x |> double``
or ``x |> _ + 1``. A missing, repeated or misplaced placeholder gives
``C2016``. For example, split ``x |> f(g(_))`` into ``x |> g(_) |> f(_)``.
To use a result twice, bind it to a name first.

Evaluation order
----------------

Cloth evaluates each input exactly once, before starting the next
stage. For a method call this means the input runs even before the
receiver. Explicit arguments run in written order, followed by omitted
defaults in parameter order. The position of ``_`` selects where the
saved value goes.

.. code-block:: text

   fn<int> next(int& cursor) {
       cursor++;
       return cursor;
   }

   fn<int> pair(int a, int b) = 10 * a + b;

   fn<int> order() {
       int cursor = 0;
       return next(cursor) |> pair(next(cursor), _);
   }

``order()`` returns 21. The pipeline saves 1, then the first argument
evaluates to 2, so the call is ``pair(2, 1)``. Writing
``pair(next(cursor), next(cursor))`` would give 12.

Write ``|>`` as one token. Spaces and line breaks around it are optional.
It groups from left to right, below ``||`` and above ``?:`` in the
`precedence table <Operators.rst#grouping>`_. It cannot be overloaded.

Guards and nullable values
--------------------------

A nullable input stays nullable until an operation handles it. Use
`guarded access <Access.rst>`_ on a nullable receiver, as in
``meter |> _?.tick(1) ?: 7``. The fallback applies to the result of
the pipeline. To supply a fallback input, write ``(raw ?: 0) |> twice(_)``.

.. code-block:: text

   result = read() {
       |> cache?.lookup(_, options())
   } ?: fallback() |enabled|;

If ``enabled`` is false, the `assignment guard
<../statements/Bindings.rst#assignment-guards>`_ skips the entire
assignment, including ``read()``. Otherwise ``read()`` runs before Cloth
checks ``cache``. An absent cache skips ``options()`` and ``lookup``
and runs ``fallback()``. In ``cache?.lookup(read(), options())``,
an absent cache skips both arguments.

A trailing `return guard <../statements/ControlFlow.rst#jump-guards>`_
also covers the whole statement. To make one transformation conditional,
use a match stage. A ``return``, ``break`` or ``continue`` in an arm
skips the remaining stages. Cloth still checks the names and types
in those stages. See the `control flow examples
<../../../Compiler/Tests/Frontend/Driver/pipeline-flow.co>`_.

Results and types
-----------------

Each ``|>`` requires exactly one input. The last stage can return
several results to a `binding or assignment
<../statements/Bindings.rst#receiving-several-results>`_.

.. code-block:: text

   fn<int, int> neighbors(int n) = n - 1, n + 1;

   fn<int> upper() {
       int low, high := 10 |> neighbors(_);
       return high;
   }

Here ``low`` is 9 and ``high`` is 11. To keep only the second result,
write ``int _, high := 10 |> neighbors(_);``. A call with no results can
end a pipeline used as a statement. To continue after a call with
several results, bind them first and choose which one to pass on.

The expected result type can guide inference through several stages.
Both calls to ``keep`` below use ``unsigned int<8>``.

.. code-block:: text

   fn<T> keep<T: unsigned int<_>>(T value) = value;
   fn<unsigned int<8>> answer() = 42 |> keep(_) |> keep(_);

Array literals follow the usual inference rules. Given
``fn<T> firstOr<T>(T[] values, T fallback)``, the call
``[] |> firstOr(_, 42)`` infers ``int`` from the fallback. In
``[42] |> first(_)`` with ``fn<T> first<T>(T[] values)``, the element
itself supplies the type. See the `runnable inference examples
<../../../Compiler/Tests/Frontend/Driver/pipeline-context.co>`_.

A `constant initializer <../source/Visibility.rst#file-and-type-constants>`_
can use a pipeline when the input and every operation it evaluates are
permitted at compile time. Here ``SAMPLE`` has the signed value ``-5``.

.. code-block:: text

   const unsigned int<16> BITS = 0xFFFB;
   const int<16> SAMPLE = BITS |> _ -> int<16>;

Storage and ownership
---------------------

The placeholder supplies a value. It cannot satisfy a
`reference parameter <Calls.rst#reference-parameters>`_, even a read-only
one. For ``fn increment(int& n)``, call ``increment(count)`` directly.
A `pointer parameter <Calls.rst#pointer-parameters>`_ can receive an
explicit address, as in ``&count |> incrementPointer(_)``.
The usual lifetime checks apply.

When a numeric binding has an active `Constrained state
<../statements/Bindings.rst#querying-the-constrained-state>`_,
``x |> _ -> Number`` preserves its bounds. You can also test a candidate
directly with ``x |> _::Constrained::accepts(42)``.

An array receiver such as ``items |> _.append(99)`` modifies the captured
copy. The original array keeps its length. A class handle still refers
to the same instance. Passing ``item |> inspect(_)`` borrows the instance.
Use ``std::move(item) |> sink?.consume(_)`` to
`transfer ownership <../objects/Ownership.rst#passing-ownership-to-a-function>`_.
The move takes effect even when ``sink`` is absent. If a call is skipped
or an argument exits early, Cloth cleans up the pending owner once.
See the `destructor trace
<../../../Compiler/Tests/Frontend/Driver/pipeline-ownership.co>`_.
