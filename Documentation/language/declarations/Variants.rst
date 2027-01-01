.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Variants
========

A variant holds one of a fixed set of named cases. Each case declares its
own fields. You supply the field values when you construct the case. For
example, a lexer can put the number it just read into ``Token.Integer``
and use ``Token.End`` when there is no more input.

.. code-block:: text

   typedef<variant> Token {
       pub {
           Integer(int value),
           Identifier(string name),
           End;
       }
   }

   fn<string> describe(Token token) = token... {
       when .Integer(n) |n < 0| = "negative";
       when .Integer(n) = #"number {n}";
       when .Identifier(name) = name;
       when .End = "end";
   };

``describe(Token.Integer(42))`` returns ``"number 42"``. The first pattern
matches, but its guard fails. The next arm binds the same number to its
own ``n``. With ``describe(.End)``, the parameter type supplies ``Token``
and the last arm returns ``"end"``.

Declaring and constructing cases
---------------------------------

Write at least one case. Each field has a type and a name. Names must
be distinct within a case. Cases follow the usual `visibility rules
<../names/Visibility.rst>`__. Use ``pub`` on individual cases or put several
in a ``pub { ... }`` group. The word ``variant`` remains available as an
identifier outside the declaration kind.

.. code-block:: text

   typedef<variant> Event {
       pub Click(int x, int y),
       pub Resize(int width, int height),
       pub Quit;
   }

   fn<int> horizontal(Event event) = event... {
       when .Click(x, _) = x;
       when .Resize(width, _) = width;
       when .Quit = 0;
   };

   fn<int> example() {
       Event window := .Resize(height = 720, width = 1280);
       def click := Event.Click(10, 20);
       return horizontal(window) + horizontal(click);
   }

``example()`` returns 1290. Arguments run once in written order, so
``height`` is evaluated first. The pattern still receives ``width`` first
because it follows the declaration. A ``_`` discards one field.

Supply each field once, with positional arguments before named ones.
Omit parentheses for a case without fields. Write the type before the dot
when the context supplies no expected type. For example, ``def click :=
.Click(10, 20);`` needs either ``Event.Click`` or a declared ``Event``
destination. An unknown case, missing context or wrong argument count
produces ``C3165``.

Generic payloads
----------------

.. code-block:: text

   typedef<variant> Either<A, B> {
       pub Left(A value), pub Right(B value);
   }

   fn<string> message(Either<int, string> result) = result... {
       when .Left(code) = #"error {code}";
       when .Right(text) = text;
   };

In ``message(.Right("Hello"))``, ``text`` has type ``string``. Write
``Either<int, string>.Left(3)`` to supply both type arguments explicitly.
A recursive path through inline fields needs indirection, such as a class
handle. Making a field nullable still requires room for the present value.

Nested patterns
---------------

When a field holds another variant, you can test its case and bind its
fields in the same arm. Each dot uses the type of the corresponding field.

.. code-block:: text

   typedef<variant> Token { pub Integer(int value), pub End; }
   typedef<variant> Result<T> { pub Ok(T value), pub Error(string why); }

   fn<string> label(Result<Token> result) = result... {
       when .Ok(.Integer(0)) = "zero";
       when .Ok(.Integer(n)) |n < 0| = "negative";
       when .Ok(.Integer(n)) = #"number {n}";
       when .Ok(.End) = "done";
       when .Error(message) = message;
   };

The first arm handles only zero. The guard in the second arm can read
``n``. The third arm covers every remaining integer, so the match is
exhaustive once it also handles ``.Ok(.End)`` and ``.Error(message)``.
See `patterns and guards <../control-flow/Patterns.rst>`__ for the rules
for literals, nullable fields and unreachable arms.

Choosing a default
------------------

Mark at most one case with ``default``. The case must be accessible
where you use the `default expression <../expressions/Defaults.rst>`__.
Cloth gives each field of the chosen case its own default value.

.. code-block:: text

   typedef<variant> Cursor {
       pub End, pub default At(int offset, string source);
   }
   typedef<variant> Step<T> { pub Yield(T item), pub default Done; }

   fn<bool> initial() {
       Cursor cursor := default;
       Cursor? optional := default;
       Step<int> step := default;
       return cursor == .At(0, "") && optional == null && step == .Done;
   }

With no marked case, a required variant has no default. A required
class handle cannot be a field of the default case. A nullable handle
can, since it starts at ``null``. For a generic field, the concrete type
argument must support ``default`` when you request the value. A second
default case or a missing default value produces ``C3164``.

Methods, operators and equality
-------------------------------

Declare `methods and type functions <../objects/Methods.rst>`__ and
`operators <../operators/Overloading.rst>`__ after the cases. Inside a method,
match ``self`` to read the active fields.

.. code-block:: text

   typedef<variant> Distance {
       pub Unknown, pub Steps(int count);

       pub fn<self> measured(int n) = .Steps(n);
       pub mt<int> amount() = self... {
           when .Steps(n) = n;
           when .Unknown = 0;
       };
       pub operator +(int n) -> int = amount() + n;
   }

   fn<int> total() {
       Distance d := Distance.measured(40);
       return d + 2;
   }

Two values of the same concrete variant type compare equal when they
have the same case and all its fields compare equal. This
`generated equality <../operators/Equality.rst#default-equality>`__
requires a usable equality comparison for every field of every case.
An applicable overload takes precedence. A bare case pattern always
tests the case directly, even if you overload ``==``.

When ``First`` declares ``operator ==(Second peer)``, the parameter
supplies the type for ``first == .B(7)``. The case ``B`` belongs to
``Second``.

Variants have no automatic integer conversion, ``::name`` or ``::values``.
For named constants with declaration-time data, see `enums <Enums.rst>`__.

See `aggregate ownership <../ownership/AggregateOwnership.rst#variant-payloads>`__
for copying and moving a payload and `compiled libraries
<../../compiler/driver/Libraries.rst>`__ for native export restrictions.

`Type declarations <index.rst>`__
