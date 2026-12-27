.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type declarations
=================

A ``typedef`` declaration names a struct, enum, class, or interface.
Structs group fields into a value. Enums name a set of cases. Classes
and interfaces declare methods on objects. An empty class, interface, or
struct can end directly after its header. For example,
``typedef<class> Marker;`` defines the same class as ``typedef<class> Marker {}``.

Structs
-------

A positional literal such as ``{true, {true, 42}}`` initializes fields
in declaration order. Each initializer is evaluated once. If one returns
from the function, later fields are skipped. Copying a struct copies
its nested struct fields as well. If a field owns a class instance, the
copy gets an alias. See `Arrays and struct fields
<../objects/Ownership.rst#arrays-and-struct-fields>`_.

Declare fields before functions, methods, and operators.
Each field list ends with a semicolon and can contain several fields
separated by commas. Wrap a list in ``pub { ... }`` to make every field
in it public.

.. code-block:: text

   typedef<struct> Inner {
       pub { bool ready, int<12> value; }
   }
   typedef<struct> Sample {
       pub { bool tagged, Inner inner; }
   }

   pub fn<int> main() {
       Sample sample = {true, {true, 42}};
       def original := sample;
       sample.inner.value = 7;
       return sample.inner.value -> int
           |sample.tagged, sample.inner.ready, original.inner.value == 42|;
       return 1;
   }

The write changes ``sample.inner.value``, and the earlier copy still holds
42. All three `return guards <../statements/ControlFlow.rst#jump-guards>`_
pass, so the program returns 7. Numeric fields of a mutable local also
support compound assignment and standalone increment or decrement. See the
`nested struct example <../../../Compiler/Tests/Frontend/Driver/Inputs/nested-struct.co>`_.

A field can itself have a nullable type. A nullable struct containing
all zero fields is present. After checking for ``null``, fields can be
read and written through the stored value. See the `nullable struct
example <../../../Compiler/Tests/Frontend/Driver/Inputs/nullable-struct-values.co>`_.

Copying a range field preserves both endpoints and whether the end is
included. In the `range field example
<../../../Compiler/Tests/Frontend/Driver/Inputs/struct-range-fields.co>`_,
``window.bounds`` holds ``13..=15`` when the program copies the struct.
After ``window.bounds = null``, the check ``15 : saved.bounds`` still succeeds.

A struct's storage must be finite. A field cannot contain the same struct
again by value, even through another struct or a nullable field. A class
reference can link a struct back to an object that holds it. See the
`recursive field examples
<../../../Compiler/Tests/Frontend/Semantic/recursive-storage.co>`_.

Struct and class guards
-----------------------

A guard on a struct or class declares an **invariant**. It describes
which combinations of fields and active states form a valid value.
For example, a pair of bounds can move past its old upper limit as long
as the new lower and upper limits are in order.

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

This returns 42. The `method guard <../expressions/Calls.rst#function-and-method-guards>`_
checks the arguments on entry. The type guard checks the stored pair
after both writes. Splitting the assignment into ``low = a;`` followed by
``high = b;`` would fail at the first write, when the pair is ``{40, 3}``.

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
operators, formatting (including ``::str``), construction, deletion, writes,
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
  <../statements/Bindings.rst#grouped-updates>`_ check each affected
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
  reads it. A false `state guard <../objects/States.rst#state-guards>`_
  or `assignment guard <../statements/Bindings.rst#assignment-guards>`_
  skips the operation and its check.

Cloth reports ``C3159`` when it can prove a violation at compile time.
Otherwise a failed check reports ``C5002`` on standard error, highlights
the operation and the failing condition, and exits with status 1 in every
build. For ``Bounds``, the pair ``{40, 3}`` fails invariant 2 of 2.
There is no rollback. See `invariant diagnostics
<../../compiler/driver/Diagnostics.rst#failed-type-invariants>`_ and the
`executable examples <../../../Compiler/Tests/Frontend/Driver/type-guards.co>`_.

Enums
-----

An enum requires at least one case. Separate cases in each list with commas
and end the list with a semicolon. Wrap a list in ``pub { ... }`` to make
all its cases public. Cases have integer tags starting at zero
in declaration order, including private cases. A case can also supply
values for named, read-only payload fields. In the enum header, ``Type name``
declares a private field. Use ``pub Type name`` to expose one field or
``pub { Type first, Type second }`` to expose several. Cases supply values
in field order, including fields inside a group. Use ``= value`` to supply
a default when a case omits that field. Older headers can spell a payload
field ``def<Type> name``. It still holds a read-only case value.

.. code-block:: text

   typedef<enum> Mode(pub int code = 7) { pub Off, pub On(42); }

   pub fn<int> main() {
       Mode mode = Mode.On;
       return mode.code;
   }

``Mode.Off.code`` is 7. The program selects ``Mode.On`` and returns 42.
A nullable payload field can default to ``null``. Built-in ``==`` and
``!=`` compare tags of the same enum, so two cases with identical
payloads can compare unequal. Casting a case or stored enum to ``int``
gives its tag. Casting a nullable enum to ``int?`` preserves absence.
See the `enum example <../../../Compiler/Tests/Frontend/Driver/Inputs/enum-payload.co>`_
and its `payload reads <../../../Compiler/Tests/Frontend/Driver/Inputs/enum-payload-reads.co>`_.

An enum constant keeps its declared type. With the ``Mode`` declaration
above, you can select a case by name or by its position in ``Mode::values``.

.. code-block:: text

   const usize COUNT = Mode::values::size;
   const Mode LAST = Mode::values[COUNT - 1];
   const int TAG = LAST -> int;
   const int CODE = LAST.code;
   const string LABEL = LAST::name;

Here ``LAST`` is ``Mode.On``, ``TAG`` is 1, ``CODE`` is 42, and ``LABEL`` is
``"On"``. An index outside the case list reports ``C3039`` in a constant
initializer. You can read visible payload fields of a constant case when
their types also support constants. The compiler uses the field default
if the case omits the value. User-defined operators still require runtime
evaluation. See the `enum constants example
<../../../Compiler/Tests/Frontend/Driver/enum-constants.co>`_.

A field whose type is another enum can use one of that enum's accessible
cases as its default or as an explicit case argument. Here
``Theme.Light.accent`` is ``Color.Blue`` and ``Theme.Dark.accent`` is
``Color.Red``.

.. code-block:: text

   typedef<enum> Color { pub Red, pub Blue; }
   typedef<enum> Theme(pub Color accent = Color.Blue) { pub Light, pub Dark(Color.Red); }

Declare an instance method with ``mt`` after the cases. Here the block
makes both cases and ``getName()`` public. Inside the method, ``name`` and
``self.name`` both read the current case's private payload field.

.. code-block:: text

   pub typedef<enum> TokenType(string name) {
       pub {
           EndOfFile("EOF"), Identifier("Identifier");
           mt<string> getName() = name;
       }
   }

   fn<string> tokenName(TokenType type) = type.getName();

Calling ``tokenName(TokenType.EndOfFile)`` returns ``"EOF"``. See the
`runnable enum method example <../../../Compiler/Tests/Frontend/Driver/enum-methods.co>`_.

An equality operator can reject an absent ``int?`` payload with
``return false |code == null|;``. On the next line, you can pass either
``code`` or ``self.code`` to an ``int`` parameter. See the
`nullable payload example <../../../Compiler/Tests/Frontend/Driver/Inputs/enum-payload-narrowing.co>`_.

Classes and interfaces
----------------------

The built-in ``Object`` starts with an empty set of states. A class can
choose one named ``default`` or inherit its base class's choice. Its
instances can enter and leave additional states independently.

.. code-block:: text

   typedef<class> Player(pub int id) {
       pub Player() : (1) {}
       pub state<int> ::track();
       pub state<int> Playing { mt<int> track() = state; }
       pub state<void> Muted;
   }

   pub fn<int> main() {
       Player player := Player::new();
       Player controls := player;
       return 1 |player is Playing|;
       controls -> Playing(42);
       controls -> Muted;
       return 2 |!(player is Playing && player is Muted)|;
       player <- Muted;
       int result := player::track();
       return result;
   }

The new player has an ``id`` of 1 and ``player is Playing`` is false.
``controls`` and ``player`` refer to the same object. Muting and unmuting
through either reference preserves the track. The call to ``player::track()``
reads the ``Playing`` payload and the program returns 42.
See `Initial state <../objects/States.rst#initial-state>`_
for inherited defaults and the runnable example.

An interface can require a method or supply a default body. A method
signature and a parenthesized default each end with a semicolon. A
braced default ends at its closing brace. A class
lists its base class and implemented interfaces after its name and
constructor parameters. A class can inherit the interface default or
replace it with a public override. A class has at most one base class.
Write ``final typedef<class>`` to prevent other classes from inheriting it.
A class can declare a destructor as ``~Name { ... }``. Cloth destroys
`owned fields <../objects/Ownership.rst#class-fields>`_ after the destructor
chain finishes. See `Object ownership <../objects/Ownership.rst>`_ for
what happens to aliases.

.. code-block:: text

   typedef<interface> Reading {
       pub mt<int> read() = default (7);
   }

   typedef<class> Gauge : Reading {
       pub override mt<int> read() = 42;
   }

   fn<int> measure(Reading item) = item.read();

When ``measure`` takes a ``Gauge``, ``item.read()`` selects the override
in ``Gauge``. A class can use ``pub virtual mt`` to let derived classes
override a method in the same way. See the `dispatch tests
<../../../Compiler/Tests/Frontend/Semantic/dispatch.test>`_.

The interface used at the call site supplies argument labels and omitted
defaults. The instance supplies the selected method body. Two inheritance
paths to the same default can share it. If two independent interfaces
supply competing defaults for the same method, the class must choose a
body with ``pub override mt``.

An interface or virtual method can declare a
`precondition <../expressions/Calls.rst#function-and-method-guards>`_.
The selected implementation checks that condition on entry, even when
called directly through the class. Write the guard once on the original
declaration and omit it on overrides.

For a named factory or another function called through a class, struct,
or enum name, see `Functions on a type <../expressions/Calls.rst#functions-on-a-type>`_.
For creating an instance and initializing its fields, see `Constructors
<../expressions/Calls.rst#constructors>`_. For access to fields, cases,
and methods, see `Names and visibility <../source/Visibility.rst>`_.
For how ``player::track()`` selects a body, see
`State methods <../objects/States.rst#state-methods>`_.
