.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Local bindings and assignment
=============================

Write a type before a local name, or use ``def`` to infer it from the
initializer. Use ``=`` for a mutable binding and ``:=`` for an immutable
one. A function name also works as an initializer. See
`Storing a named function <../expressions/Calls.rst#storing-a-named-function>`_.
The following program returns 42 because ``saved`` keeps the value
it had when it was bound. See the `local assignment examples
<../../../Compiler/Tests/Frontend/Driver/mutable-locals.test>`_.

.. code-block:: text

   pub fn<int> main() {
       int source = 42;
       def saved := source;
       source = 7;
       return saved;
   }

For class instances, see `Local owners <../objects/Ownership.rst#local-owners>`_
for the difference between receiving a new instance and copying an alias.

A mutable numeric local also accepts ``+=``, ``-=``, ``*=``, ``/=``,
``%=``, and standalone ``++`` or ``--``. Integers also accept ``&=``,
``|=``, ``^=``, ``<<=``, and ``>>=`` for
`bitwise operations <../expressions/Operators.rst#integer-arithmetic>`_.
To start a nullable integer
at ``null``, write ``int? count = null;``. A ``for`` loop also accepts
a type or ``def`` before its binding name. See `Control flow
<ControlFlow.rst>`_.

Assignment guards
-----------------

Put one or more ``bool`` conditions before the semicolon to make a write
conditional. Cloth checks them from left to right **before either side**
of the assignment. The first false result skips the remaining checks and
the assignment. Effects of checks that ran remain.

A write to a field also has to preserve any `struct or class guard
<../types/Declarations.rst#struct-and-class-guards>`_. The assignment guard
runs before the write. The type guard checks the result after the whole
assignment succeeds.

.. code-block:: text

   fn<int> setHealth(int? next) {
       int health |0..=100| = 40;
       health = next |next != null, health::accepts(next)|;
       return health;
   }

   fn<int> spread(int low, int high) {
       low, high = high, low |low > high|;
       return high - low;
   }

``setHealth(42)`` returns 42. Both ``setHealth(null)`` and ``setHealth(101)``
return 40. The null check lets both ``health::accepts`` and the assignment
read ``next`` as an integer.
The `declaration guard <#numeric-binding-constraints>`_ on ``health``
defines the range that ``::accepts`` checks. The trailing guard applies to
one assignment statement. Declarations still require an initializer, and
``:=`` still declares an immutable binding.

In ``spread``, the guard covers the entire swap. The same rule applies
to calls returning several results, including ``_, high = limits() |ready|;``.
If ``ready`` is false, Cloth skips the call.

Compound assignments and standalone updates also accept a guard.
For example, ``items[index()] += amount() |ready|;`` skips both calls,
the index checks and the write when ``ready`` is false. When it is true,
the ordinary evaluation order and runtime checks apply. The same rule
applies to ``count++ |ready|;`` and ``count-- |ready|;``. The counter step
inside a ``for`` header has its own `step syntax <ControlFlow.rst#explicit-steps>`_.

Spaces around and inside the pipes are optional. In
``flags|=a|b|enabled, ready|;``, both checks apply to the entire update.
See `Guard pipes and bitwise OR
<../expressions/Operators.rst#guard-pipes-and-bitwise-or>`_.

The compiler still checks the assignment even for ``|false|``. Writing to
an immutable binding, assigning the wrong type or storing a constant
that violates a declared range or type guard remains an error. See the
`executable examples <../../../Compiler/Tests/Frontend/Driver/assignment-guards.co>`_
and `checking examples <../../../Compiler/Tests/Frontend/Semantic/assignment-guard-cases.test>`_.

Heap-backed locals
------------------

Write ``int x = new(42);`` to give ``x`` its own heap cell. Cloth evaluates
the initializer once and allocates storage sized and aligned for the declared
type. Reading ``x`` copies its value. Assigning to ``x`` updates the cell.

.. code-block:: text

   using std::memory;

   pub fn<int> main() {
       int x = new(42);
       int saved := x;
       int& view = x;
       x = 7;
       int y = std::move(x);
       view += 2;
       return 1 |y != 9|;
       std::free(y);
       return saved;
   }

This program returns 42. The reference ``view`` still points to the same
integer after ``y`` takes ownership. The call ``std::free(y)`` releases the cell
immediately. The earlier copy ``saved`` keeps its value. Access through
``view`` after the release produces a runtime error.

A live owner releases its cell automatically when its block ends, including
on ``return``, ``break``, and ``continue``. Each path releases the cell once.
An owned array or struct also releases its backing buffers. A cell
initialized with ``new(Item::new())`` destroys the item when the cell is
released. A cell initialized with ``new(existing)`` leaves the named
owner responsible for the instance. See `Heap cells
<../objects/Ownership.rst#heap-cells>`_.

Use ``new(value)`` or ``move(cell)`` in a single eager local initializer,
as a value argument to a direct Cloth call, or as the return value of an
ordinary function. Moving a cell preserves its declared type, address,
and numeric constraint, even when it contains a class handle. Only a
heap cell can be freed with ``free``. For ordinary class locals, see
`Moving a class instance <../objects/Ownership.rst#moving-a-class-instance>`_.

Using a consumed cell binding produces ``C3148``, including when the move
or release happened on just one path leading to the use. The diagnostic
points to the operation that consumed the owner. For a copy, write
``int y = x;``. Passing ``x`` to a value parameter or returning ``x``
also copies the payload. See `Passing heap ownership
<../expressions/Calls.rst#passing-heap-ownership>`_, `Returning heap ownership
<../expressions/Calls.rst#returning-heap-ownership>`_, the
`Memory example <../../../Compiler/Tests/Frontend/Driver/stdlib-memory.co>`_
and the `scope-exit tests <../../../Compiler/Tests/Frontend/Driver/Inputs/heap-ownership-scopes.co>`_.

Local references and pointers
-----------------------------

Use ``T& alias = target;`` to give writable storage another name.
Assigning to that name updates the original local. Use ``&x`` to take
its address and ``*p`` to read or write through a pointer. An eager
integer, float, boolean, character, class handle, or pointer can supply a slot.
Writing through a borrow requires mutable storage. A numeric local keeps
its `declaration guard <Bindings.rst#numeric-binding-constraints>`_ on writes through
either a reference or a pointer.

.. code-block:: text

   pub fn<int> main() {
       int count = 2;
       int& alias = count;
       def saved = alias;
       alias += 1;
       def p = &count;
       int** pp = &p;
       **pp = *p + 1;
       return count ** saved;
   }

This returns 16. Reading ``alias`` copied the integer 2 into ``saved``.
Both later writes update ``count``. In a type, ``**`` adds two pointer
layers. At the start of an operand it dereferences twice. Between
operands it raises the left value to a power.

A call that returns ``int&`` can also supply the slot in
``int& alias = slot(count);``. To copy its current integer, write
``def saved = slot(count);``. See `Returning a borrowed reference
<../expressions/Calls.rst#returning-a-borrowed-reference>`_.

Assigning ``p = &other;`` redirects a mutable pointer. Declaring
``def p := &count;`` fixes its address and still permits ``*p = 7;``.

Declare a pointer that can be absent with ``int*? p = null;``.
Assigning ``p = &count;`` establishes that ``*p`` is valid.
After assigning a possibly absent pointer, check ``p != null`` before
the next dereference. Assigning ``p = null;`` clears any earlier
presence proof. In ``int**?``, the outer pointer can be absent.

With ``int? value = null;``, the expression ``&value`` has type
``int?*`` and points to the whole nullable slot. This type stays the
same inside ``if (value != null)``. A present value written through
the pointer or through an ``int?&`` alias can be read from the original
local. Writing ``null`` through either name clears it.

.. code-block:: text

   pub fn<int> main() {
       int? value = null;
       int?& alias = value;
       def p = &value;
       *p = 42;
       int saved = alias;
       *p = null;
       return value |value != null|;
       return saved;
   }

Write ``int& view := count;`` for a read-only reference. Reading
``view`` observes the current value of ``count``, including later writes
through another name. The target can also be immutable or carry a
numeric constraint. A read-only view can supply another read-only
reference. Taking ``&view`` produces a pointer to read-only storage.

With ``int*& slot := p;``, the view follows the original pointer slot.
Redirecting ``p`` changes which integer ``*slot`` designates. Writing
``*slot = 7;`` updates that integer. Assigning to ``slot`` itself is an
error. A ``final int*& slot`` parameter has the same behavior during a call.

Use ``const int* p`` to give ``p`` read-only access to an integer. For a
mutable integer, ``&x`` produces ``int*``. If ``x`` is an
immutable binding or a read-only reference,
``&x`` produces ``const int*``. Either type can initialize ``p``. Changes
through another writable name remain visible.

.. code-block:: text

   pub fn<int> main() {
       int count = 40;
       const int* view = &count;
       count += 2;
       return *view;
   }

This returns 42. The ``=`` binding lets ``view`` take another address.
Writing ``const int* view := &count;`` also fixes the address held in
``view``. See `Read-only pointer parameters
<../expressions/Calls.rst#read-only-pointer-parameters>`_ for nested pointers.

Pointers can be copied among local bindings, dereferenced, and passed
to `pointer parameters <../expressions/Calls.rst#pointer-parameters>`_.
The compiler checks that each target lives long enough
for the destination. For example, assigning an inner block's local
address to an outer pointer gives ``C3147``, including through another
pointer. For writable pointer chains, the inner pointer slots must
agree on the scope of the targets they can hold. An ``int**?`` local
initialized from another pointer chain keeps its inner slot's lifetime.
Initializing it to ``null`` uses the local's scope for that lifetime.
For ``T& cell = items[i];`` and ``def p := &items[i];``, see
`Borrowing fixed-size array elements <../types/Arrays.rst#borrowing-fixed-size-array-elements>`_
and `Borrowing growable array elements <../types/Arrays.rst#borrowing-growable-array-elements>`_.
To forward a caller's address through a function result, see
`Returning a borrowed pointer
<../expressions/Calls.rst#returning-a-borrowed-pointer>`_.

Borrowing a stored field
~~~~~~~~~~~~~~~~~~~~~~~~

A field of a mutable struct local can supply a writable reference.
Replacing the struct updates the field at the same location.

.. code-block:: text

   typedef<struct> Count { pub int value; }

   pub fn<int> main() {
       Count current = {1};
       int& n = current.value;
       current = {40};
       n += 2;
       return current.value;
   }

This returns 42. An immutable struct local supplies a read-only field
borrow. Borrowing an inline field requires a non-nullable struct slot.
A struct returned by a function or index getter is a copy. Bind the
copy to a local to borrow one of its fields.

A class field can also supply a reference or pointer, including an
inline struct field such as ``box.cell.value``. Its address can be used
in the block that captures it and forwarded to direct calls. Rebinding
the class handle leaves the borrow attached to its original object.
See `Class handles and stored fields
<../expressions/Calls.rst#class-handles-and-stored-fields>`_.

Numeric binding constraints
---------------------------

A **declaration guard** restricts the initial value and every later write
to a numeric local. Write the range between pipes after the name and
before ``=`` or ``:=``. For example, ``int health |0..=100| = 50;`` allows
values from 0 through 100. The upper bound in ``|0..4|`` is exclusive.

.. code-block:: text

   fn<int> setRetries(int requested) {
       int retries |0..4| = 2;
       retries = requested;
       return retries;
   }

``setRetries(3)`` returns 3. Calling ``setRetries(4)`` writes
``Cloth runtime error: binding constraint violated`` to standard error
and exits with status 1 before storing 4. Writing ``retries = 4;``
directly in the function gives the compile-time error ``C3144``, which
points to both the write and the guard.

Both ``int n | 0..4 | = 2;`` and ``int n|0..4|=2;`` declare the same
constraint. Here the closing pipe ends the range and ``=`` starts the
initializer. Bitwise OR still works inside an endpoint, as in
``int flags |0..=(1 | 2)| = 1;``. To migrate an old binding option
block, replace the entire block with ``|range|``. Braces after ``=`` or
``:=`` still introduce struct literals or deferred initializers.

Use one guard on a single, explicitly typed, non-nullable numeric local
whose initializer runs at declaration. The type can be a signed or
unsigned integer (including ``isize`` and ``usize``) or a ``float<16>``,
``float<32>`` or ``float<64>``. In a generic function the bounds use the
local's concrete numeric type. Put the guard on the storage being
borrowed. References and pointers inherit the checks on that storage.

Use an inline range with compile-time constant endpoints or a
`named range constant <../source/Visibility.rst#file-and-type-constants>`_.
The endpoints must have the binding's exact numeric type. For example,
given ``const Range<int> VALUES = 13..16;``, the declaration
``int n |VALUES| = 14;`` allows 13, 14, and 15.
The compiler reports ``C3143`` for a local range variable, a runtime
endpoint or an empty range. A declaration guard takes exactly one range.
A comma-separated list such as ``|0..4, 8..12|`` is invalid.
Use an `assignment guard <#assignment-guards>`_ to skip a write or a
`match guard <ControlFlow.rst#patterns-and-guards>`_ to filter an arm
with a boolean condition. See the
`named constraint example <../../../Compiler/Tests/Frontend/Driver/Inputs/constants/ranges.co>`_.

An inline range can use a constant in either endpoint, as in
``|0..=Limits.MAX|``. For a ``usize`` index into an enum's case
list, ``|0..Mode::values::size|`` excludes the length itself.
You can also write a power directly in either endpoint. For example,
``|(2.0 ** -2.0)..=(2.0 ** 3.0)|``
admits values from 0.25 through 8.0, including both endpoints.

Integer bounds must fit the type's width and signedness. Floating-point
bounds must be finite and round to the binding's precision. The lower
bound is inclusive. After conversion,
``low..high`` requires ``low < high``, while ``low..=high`` also allows
a single value. For example, at ``float<16>``, ``1.0..=1.0001`` admits
only 1.0. NaN and infinities fall outside every such interval.
See `Ranges and membership
<../expressions/Operators.rst#ranges-and-membership>`_.

Both mutable and immutable bindings check their initializer. Every later
write to a mutable binding uses the same bounds, including compound
assignments, ``++``, ``--``, and writes from a deferred block. In a
grouped assignment each destination checks its own value. The check
uses the result after arithmetic and conversion to the destination type.
See the `write examples <../../../Compiler/Tests/Frontend/Driver/Inputs/binding-constraint-writes.co>`_.

A mutable reference or pointer can update a constrained local. Each store
checks the range on the slot it designates, including inside a separately
compiled Cloth library. An address returned by a function keeps that range.

.. code-block:: text

   fn set(int& n) { n = 2; }
   fn reset(int& n) { n = 9; n = 1; }

   pub fn<int> main() {
       int n |0..3| = 1;
       set(n);
       return n;
   }

This returns 2. Changing the call to ``reset(n);`` stops at ``n = 9;``
with ``binding constraint violated``. The following assignment never runs.
Reassigning a pointer to another local makes the next store use that
local's bounds. See the `runnable borrow examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/constrained_borrows.co>`_.

Querying the Constrained state
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A declaration guard activates the standard ``Constrained`` state for ``Number``.
Use ``is Constrained`` to test for it and ``::accepts(candidate)`` to test
a value without assigning it. A function that takes a ``Number`` can use
the same two operations.

.. code-block:: text

   fn<bool> allows(Number value, Number candidate) =
       value is Constrained && value::accepts(candidate);

   fn<bool> acceptsThree() {
       int<12> limit |0..=3| := 2;
       return limit is Constrained && limit::accepts(3)
           && allows(limit, 3 -> int<12>);
   }

``allows`` returns false for a plain number because the state test skips
the method call. ``acceptsThree()`` returns true. In ``limit::accepts(3)``,
the literal takes the receiver's ``int<12>`` type. Through a ``Number`` parameter,
the candidate must have the same concrete numeric type as the bounds,
including width and signedness. Calling ``allows(limit, 3)`` returns false
because the literal passed as ``Number`` has the default ``int`` type.

Given the mutable ``retries`` above, ``int plain = retries;`` copies the
current integer. ``plain is Constrained`` is false, and ``plain = 9;``
succeeds. Binding ``Number saved := retries;`` takes an immutable
snapshot of the value and its bounds. Passing or returning ``saved``
preserves both, even after ``retries`` changes. See the `runnable state
example <../../../Compiler/Tests/Frontend/Driver/Inputs/binding-constraint-state.co>`_.

Receiving several results
-------------------------

A function's results are ordered. Give each result a typed name, or
use ``def`` to infer the types.

.. code-block:: text

   fn<int, int> limits() = 1, 4;

   fn<int> span() {
       int low, int high = limits();
       return high - low;
   }

In an assignment, ``_, high = limits();`` discards the first result and
stores the second in ``high``. A single value can initialize several
names. In ``int low, high = 0;``, both bindings receive zero. See
`Calls and results <../expressions/Calls.rst#return-values-and-bindings>`_.

Deferred bindings
-----------------

A block initializer can defer a computation until the name is read.
Give its results explicit types. Each binding is read-only, even with
``=``. In ``int n, bool ok = { return 1, true; };``, reading ``n`` runs
the block and selects the first result. Reading ``ok`` runs it again
and selects the second. Any writes to captured variables take effect
on each evaluation. The inner semicolon ends the return and the outer
semicolon ends the binding. A struct literal contains field values, as in
``Point origin := {0, 0};``.
