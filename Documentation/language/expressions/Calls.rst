.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Calls and results
=================

Declaring a callable
--------------------

Use ``fn`` for a function and ``mt`` for an instance method. List result
types in angle brackets and write each parameter as its type followed by
its name. An expression body starts with ``=`` and ends with a semicolon.
A braced function ends at ``}``. Inside it, a single ``return`` can deliver several
comma-separated results with one terminator, as in ``return low, high;``.
A `jump guard <../statements/ControlFlow.rst#jump-guards>`_ on the return
applies to all results. In ``return low, high |ready|;``, Cloth checks
``ready`` before evaluating either result.

Call a public function in another file directly with a
`fully qualified call <../source/Namespaces.rst#fully-qualified-names>`_
such as ``std::console#input()``. This form needs no ``using`` directive.
The usual overload, type argument and parameter rules apply.

A top-level function can bind a C symbol with ``= interop<C>("symbol");``
or supply a C body with ``= interop<C> { ... };``. Callers use the
declared Cloth name and parameter types. See
`Calling C functions <../../compiler/driver/Objects.rst#calling-c-functions>`_
for the header preamble and supported signatures. To call a declaration
directly from a C header, import its generated module with ``using``.
See `Import a C header as a Cloth module
<../../../Shuttle/README.rst#import-a-c-header-as-a-cloth-module>`_.

A C binding can take a ``final unsigned int<8>[]`` argument. Its bytes and
length are captured together in argument evaluation order. See
`Passing a read-only byte buffer <../../compiler/driver/Objects.rst#passing-a-read-only-byte-buffer>`_.
The C code must honor the buffer's bounds, read-only access and call-length
lifetime; see the `native interop safety boundary
<../../compiler/driver/Objects.rst#native-interop-safety-boundary>`_.

.. code-block:: text

   fn<int> shift(int value, int amount ?: 1) = value + amount;

   typedef<struct> Offset {
       pub int delta;
       pub mt<int> apply(final int value) {
           return shift(amount = delta, value = value);
       }
   }

``shift(4)`` yields 5. ``shift(amount = 3, value = 4)`` yields 7.
Write ``?:`` after the parameter name to supply a default when the caller
omits the argument. With ``int? amount ?: 1``, omission supplies ``1``
and passing ``null`` supplies ``null``.
Write ``final int value`` to prevent reassignment of that parameter.
For a type parameter or an explicit type argument, see `Generic types
and functions <../types/Generics.rst>`_.

Function and method guards
--------------------------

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

``divide(84, 2)`` returns 42. Cloth rejects ``divide(84, 0)`` with
``C3157`` because it can prove the guard false. If the divisor is a
runtime value and turns out to be zero, Cloth reports the failed
precondition as ``C5001`` on standard error and exits with status 1 before
the division. The `diagnostic <../../compiler/driver/Diagnostics.rst#failed-preconditions>`_
marks the call site when available and the original condition. This applies in
all builds, including for methods with no result such as ``withdraw``.
With a balance of 100, ``withdraw(150)`` fails precondition 2 of 2.
The diagnostic highlights ``amount <= balance``.

Use an `assignment guard <../statements/Bindings.rst#assignment-guards>`_
if skipping a write is an expected outcome. For example,
``balance -= amount |amount > 0, amount <= balance|;`` leaves the
balance alone when the test fails and continues with the next statement.
To enforce a rule such as ``balance >= 0`` across every method and direct
write, put a `type guard <../types/Declarations.rst#struct-and-class-guards>`_
on ``Account``.

Writing the condition
~~~~~~~~~~~~~~~~~~~~~

* Each condition must produce a non-nullable ``bool``. Use a
  `comma-separated list <Operators.rst#guard-pipes-and-bitwise-or>`_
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
  a `declaration guard <../statements/Bindings.rst#numeric-binding-constraints>`_.
  To test a parameter against a range, write ``|n : 0..=100|``.

Call order and inheritance
~~~~~~~~~~~~~~~~~~~~~~~~~~

Cloth selects an overload using the ordinary argument rules. Guards
do not distinguish signatures or select a fallback overload. The
receiver and explicit arguments evaluate in written order, followed by
omitted defaults in parameter order. A variadic parameter holds the
assembled array. After dispatch, the selected callable checks each
precondition once. The first failure skips the remaining checks and
the body. Earlier effects remain, including effects of the failing check.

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
<../objects/States.rst#state-methods>`_.

Guards apply to Cloth functions and methods with braced or equals
bodies, including interface defaults. Constructors, destructors,
operators, ``interop<C>`` bindings and intrinsic bindings have no
signature guard. See the `executable examples
<../../../Compiler/Tests/Frontend/Driver/callable-guards.co>`_ and
`checking examples <../../../Compiler/Tests/Frontend/Semantic/callable-guard-cases.test>`_.

Functions on a type
-------------------

A class, struct, or enum can declare a function in its body. Call it
through its declaring type, as in ``Action.fromCode(7)``. The function
receives its declared arguments and can use the type's private members.
An ``mt`` receives an instance as ``self``. In a type annotation, the
same lowercase keyword names the enclosing type with its type arguments.
In a state method it names the host type. A type function can use this
spelling in its signature and in ``self::new(...)``. See the
`receiver type example <../../../Compiler/Tests/Frontend/Driver/self-type.co>`_.

.. code-block:: text

   pub typedef<class> Action(int code) {
       pub fn<self> fromCode(int code) = self::new(code);
       pub mt<bool> matches(int code) = self.code == code;
   }

   fn<bool> example() {
       def action := Action.fromCode(7);
       return action.matches(7);
   }

Inside a method, you can read fields and call other methods by name.
In ``matches``, the parameter ``code`` shadows the field, so ``self.code``
reads the field and ``code`` reads the argument.

The factory calls the primary constructor. A caller that imports ``Action``
can write ``Action.fromCode(7)`` or ``Action::new(7)``. A function on a generic type uses
the owner's type arguments, as in ``Box<int>.of(41)``. See the
`runnable type function example <../../../Compiler/Tests/Frontend/Driver/type-functions.co>`_.

Passing ownership
-----------------

A class parameter receives an alias when you pass a named instance.
It receives ownership when you pass a new instance or move its owner.
For example, ``read(Item::new(42))`` gives ``read`` the instance. The parameter
releases it on return unless the function transfers it elsewhere.

.. code-block:: text

   using std::memory;

   typedef<class> Item(pub int value);
   fn<int> read(Item item) = item.value;
   fn<Item> forward(Item item) = std::move(item);

   fn<int> example() {
       def item := Item::new(21);
       int first := read(item);
       def next := forward(std::move(item));
       return first + read(next);
   }

The first call borrows the instance. The second transfers it through
``forward`` into ``next``. Passing ``item`` by name to a function that moves
its parameter would produce ``C3161``. See `Passing ownership to a function
<../objects/Ownership.rst#passing-ownership-to-a-function>`_.

For arrays and structs, ``consume(items)`` gives the parameter independent
storage and aliases to the class instances inside. In
``consume(std::move(items))``, the parameter takes the value and its owned
instances. It can forward either value with ``std::move``. The caller
cleans up a pending move if a later argument exits before dispatch.
See `Moving arrays and structs
<../objects/Ownership.rst#moving-arrays-and-structs>`_.

Returning ownership
-------------------

Returning an owned instance hands it to the caller. Returning an alias
to an instance owned by the caller leaves that owner in place. A factory
can construct a result directly or move a parameter into the result.

.. code-block:: text

   using std::memory;

   typedef<class> Item(pub int value);
   fn<Item> choose(bool keep, Item item) {
       if (keep) return std::move(item);
       return Item::new(42);
   }

If ``keep`` is false, ``choose`` releases its owned parameter on return.
The caller can bind the result, pass it on, or let it expire at the end
of the statement. The same rules apply to recursive calls and conditional
results. See the `return examples
<../../../Compiler/Tests/Frontend/Driver/Inputs/value-ownership-returns.co>`_.

Reference parameters
--------------------

A Cloth function can take a writable scalar reference.
Pass the variable directly. This program returns 3.

.. code-block:: text

   fn bump(int& n) {
       n += 1;
   }

   pub fn<int> main() {
       int count = 2;
       bump(count);
       return count;
   }

With ``int n`` as the parameter, the same caller returns 2. A writable
reference argument must supply writable storage of the
exact declared type. A directly stored field, an array element,
a local reference, or a dereference can also supply it. See
`Borrowing fixed-size array elements <../types/Arrays.rst#borrowing-fixed-size-array-elements>`_
and `Borrowing growable array elements <../types/Arrays.rst#borrowing-growable-array-elements>`_
for the lifetime of each cell. Two reference arguments can designate
the same slot, and each write is immediately visible through both.
Arguments are evaluated once in written order.

When the caller's numeric local has a declaration guard, a write through
the parameter checks the caller's bounds before storing the value. The
same rule applies to a write through a pointer parameter. See
`Numeric binding constraints <../statements/Bindings.rst#numeric-binding-constraints>`_.

Use ``final int&`` to read the caller's integer through a reference.
The target can be an eager mutable, immutable, or constrained local,
a parameter, a reference to that storage, or a dereference. A literal,
computed value, deferred binding, or local of a different width cannot
supply the required slot.

.. code-block:: text

   fn<int> observe(final int& view, int& writer) {
       writer += 1;
       return view;
   }

   pub fn<int> main() {
       int count = 41;
       int& view := count;
       return observe(view, count);
   }

This returns 42. Both references designate ``count``. The function can
forward ``view`` to another read-only parameter or pass ``&view`` as a
``const int*``. Assigning to ``view`` or passing it to a writable
reference produces a compile error. See the
`runnable read-only reference example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/read_only_references.co>`_.

A writable ``int?&`` parameter can fill or clear the caller's nullable
slot. After the call, check presence again before reading the payload.
A ``final int?&`` parameter can observe the slot and preserves a caller's
proof when the call has no other way to write it.

.. code-block:: text

   fn clear(int?& slot) { slot = null; }

   pub fn<int> main() {
       int? value = 42;
       clear(value);
       return value |value != null|;
       return 0;
   }

Given overloads taking ``int`` and ``int&``, a writable integer local
matches both and the call is ambiguous. A literal or immutable integer
selects the value overload. With ``int`` and ``final int&``, an immutable
integer local also matches both, and a literal selects the value overload.
Declaring both ``f(int& x)`` and ``f(final int& x)`` gives a duplicate
signature because ``final`` alone does not distinguish overloads.

Reference parameters require a direct call. They work through ordinary
source imports. Native libraries can also export references to scalar
storage. See `Local references and pointers
<../statements/Bindings.rst#local-references-and-pointers>`_ and
`Native libraries <../../compiler/driver/Objects.rst#native-libraries>`_.

Class handles and stored fields
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A plain ``Box`` parameter receives a copy of the object handle. A
``Box&`` parameter can also replace the handle in the caller's slot.
Taking ``&box`` gives a pointer to that slot. Taking ``&box.value``
captures the field on the object selected at that point.

.. code-block:: text

   typedef<class> Box(pub def<int> value, bool ready) {
       pub Box(int n) : (n, true) {}
   }

   fn replace(Box& slot, Box next) { slot = next; }

   pub fn<int> main() {
       Box box = Box::new(1);
       Box other := Box::new(40);
       def field := &box.value;
       replace(box, other);
       *field = 2;
       return box.value + *field;
   }

This returns 42. The call copies an alias to ``other`` into ``box``.
After ``replace``, ``box.value`` reads 40 and ``*field`` still accesses
the original object. Passing a fresh instance instead gives ``box``
ownership of the replacement and destroys the instance it previously owned.
Passing ``box.value`` to an ``int&`` parameter captures its field in
written argument order. A later argument can rebind ``box``, and the
reference still designates the captured field. See `Aliases and lifetime
<../objects/Ownership.rst#aliases-and-lifetime>`_ for what happens if the
object is destroyed during the call.

Pointer parameters
------------------

A direct Cloth call can borrow a non-null pointer for the duration of
the call. Pass an address such as ``&a`` or an existing pointer of the
matching target type. The callee receives its own copy of the address.

.. code-block:: text

   fn redirect(int* p, int* other) {
       p = other;
       *p = 7;
   }

   pub fn<int> main() {
       int a = 2;
       int b = 0;
       def p = &a;
       redirect(p, &b);
       return *p + b;
   }

This returns 9. The caller's ``p`` still points at ``a``, and the callee
wrote 7 into ``b``. Declaring ``final int* p`` fixes the callee's copy
and still permits a write through ``*p``. An optional parameter can
default to an earlier pointer, and a scalar default can read its target.

Pointers can be forwarded in direct calls, including across source
imports. With ``int** slot``, a callee can write the scalar through
``**slot``. Storing an address in the caller's pointer slot requires
proof that the target lives long enough. The compiler rejects the
address of a callee local and a borrow from an independently supplied
parameter there. See the `runnable pointer parameter example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/pointer_parameters.co>`_.

A parameter of type ``T*?`` accepts a matching pointer, a matching
nullable pointer, or ``null``. Check for presence before dereferencing.
With ``int count = 42;``, this function returns 42 for
``readOrZero(&count)`` and 0 for ``readOrZero(null)``.

.. code-block:: text

   fn<int> readOrZero(int*? p) {
       return *p |p != null|;
       return 0;
   }

The `return guard <../statements/ControlFlow.rst#jump-guards>`_ checks
``p != null`` before evaluating ``*p``. Assigning ``p = null;`` clears the
callee's copy. When ``p`` is present, a write through ``*p`` updates
the caller's target. An optional parameter can default to ``null`` or to an
earlier pointer of a compatible type. See the `runnable nullable pointer example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/nullable_pointers.co>`_.

An ``int?*`` parameter takes the address of a nullable integer. A callee
can write ``*p = null;`` even with ``final int?* p``, so a call through
that pointer also invalidates a presence check on its target.
A parameter of type ``int*?&`` can clear the caller's pointer itself.
Check the pointer again before dereferencing it. See the
`runnable nullable storage example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/nullable_storage.co>`_.

Read-only pointer parameters
~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Declare ``const int* p`` to read an integer through its address. A write
such as ``*p = 7;`` is a compile error. The caller can supply either a
writable or a read-only pointer. If overloads accept both, a writable
pointer selects ``int*`` and a read-only pointer selects ``const int*``.

.. code-block:: text

   fn<int> read(const int* p) = *p;

   pub fn<int> main() {
       int answer := 42;
       def p = &answer;
       return read(p);
   }

This returns 42. A ``const int* p`` parameter may take another address.
Use ``final const int* p`` to fix that address too. A ``final int* p``
still permits writes to the integer. A parameter default can call
``read(&n)`` on an earlier integer. A pointer produced by a default must
designate storage that outlives the evaluation, such as the caller's
slot for an earlier reference parameter.

In ``const int?*``, the integer slot can hold ``null``. In ``const int*?``,
the pointer itself can hold ``null``. Passing the first type to a reader
preserves a presence check on its target if the call has no other way
to write that slot.

Write ``int* const* pp`` to read the intermediate pointer slot and write
the integer with ``**pp = 7;``. In ``const int** pp``, the intermediate
slot can instead be updated with a pointer to a read-only integer.
A conversion can drop write access at the outer pointer layer. The
type stored in that slot must match exactly, so passing an ``int**``
to a ``const int**`` parameter is an error. See the
`runnable read-only pointer example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/read_only_pointers.co>`_.

Returning a borrowed pointer
----------------------------

A concrete Cloth function can return one pointer into its
caller's storage. Write the pointer type in the usual result brackets.
This program returns 42.

.. code-block:: text

   fn<int*> same(int* p) = p;

   pub fn<int> main() {
       int count = 41;
       *same(&count) += 1;
       return count;
   }

Every path that returns an address must draw it from the same pointer
or reference parameter. For example, ``fn<int*> addr(int& n) = &n;``
returns the caller's slot, and ``fn<int*> inner(int** pp) = *pp;`` returns
the pointer held in that slot. A ``const int*`` result grants read access.
A ``T*?`` result can also return ``null``. Cloth infers the source from
the function body. Recursive calls that would require the compiler to
infer the same result before finishing that body produce ``C3147``.

Reassigning a by-value parameter changes which address it holds. A copy
saved before reassignment still designates the original target. Returning
``&local``, or returning ``p`` after assigning ``p = &local;``, produces
``C3147``. At the call site, the result inherits the lifetime of the
argument captured in written order. An omitted pointer argument follows
its default back to the earlier argument it borrows.

When passing a pointer to a pointer, distinguish the slot passed to
the function from the address it contains. This program returns 42.

.. code-block:: text

   fn<int*> inner(int** pp) = *pp;
   fn<int*> relay(int* p) = inner(&p);

   pub fn<int> main() {
       int n = 41;
       *relay(&n) += 1;
       return n;
   }

``relay`` owns the local pointer slot ``p``. The result of ``inner``
points to ``n``, which belongs to the caller. Returning ``&p`` itself
from a function with result type ``int**`` would produce ``C3147``.
If a later argument redirects ``p``, a function reading ``*pp`` sees
the address in the slot when the function starts.

A caller can pass a stored field or array cell to ``same``. The returned
pointer retains the original deletion or array invalidation checks, including
across a native library boundary. See the `imported pointer-result example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/pointer_results.co>`_.

Returning a borrowed reference
------------------------------

Write ``fn<int&>`` to return a writable integer slot. Binding the result
with ``int&`` gives that slot another name. Using the call in a value
binding reads the integer at the time of the call.

.. code-block:: text

   fn<int&> slot(int& n) = n;

   pub fn<int> main() {
       int count |0..3| = 1;
       int& alias = slot(count);
       def saved = slot(count);
       alias = 2;
       return 10 * saved + count;
   }

This returns 12. The write through ``alias`` changes ``count`` to 2,
and ``saved`` still holds 1. Changing the write to ``alias = 3;`` stops
the program with ``binding constraint violated``. The upper endpoint of
``0..3`` is exclusive.

A concrete Cloth function can return one reference to scalar
storage. Every returning path must select writable storage of exactly
the declared target type from the same caller parameter. A reference
parameter can supply the slot directly. A pointer parameter can supply
it through a dereference, as in ``fn<int&> cell(int* p) = *p;``.
A local alias to either slot can also be returned. Returning a local
variable's own slot or a by-value parameter's own slot produces
``C3147``. Returning a temporary or a read-only view produces ``C3146``.

Pass ``slot(count)`` to another reference parameter to forward the slot,
or take ``&slot(count)`` to get its pointer. Each evaluates the call once.
A reference returned from an ``if`` expression takes its slot from the
selected arm. Stored fields and growable array cells passed by the caller
retain their deletion and invalidation checks, including across a native
library call. See the `runnable reference-result example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/reference_results.co>`_.

Writing through a reference result
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A call returning writable ``T&`` can appear on the left of ``=`` or a
compound assignment. For example, ``slot(count) = 2;`` assigns 2 to
``count``. A numeric result also supports postfix ``++`` and ``--``.
End each write with a semicolon.

.. code-block:: text

   fn<int&> counted(int& n, int& calls) {
       calls++;
       return n;
   }

   pub fn<int> main() {
       int count |0..3| = 1;
       int calls = 0;
       counted(count, calls) += 1;
       return 10 * calls + count;
   }

The program returns 12. Cloth calls ``counted`` once, reads 1 from
``count``, and stores 2. Changing the statement to
``counted(count, calls) += 2;`` attempts to store 3 and stops with
``binding constraint violated``. With the
`assignment guard <../statements/Bindings.rst#assignment-guards>`_
in ``counted(count, calls) += 1 |count == 0|;``, Cloth skips the call
and the update. The program returns 1.

Cloth captures the slot before evaluating the right-hand side. A compound
assignment also reads the old value at that point. If the right-hand side
redirects a pointer used to select the slot, the write still goes to the
original slot. Deleting the object that owns a field or invalidating a
borrowed array element during the right-hand side causes the store to
fail. For a function returning ``T*``, use an explicit dereference such
as ``*address(count) = 2;``. See the `runnable direct-write example
<../../../Compiler/Tests/Frontend/Driver/Inputs/storage_refs/reference_result_writes.co>`_.

Storing a named function
------------------------

A bare function name gives you the function itself. An inferred local
gets its parameter and result types from the declaration. This program
returns 42.

.. code-block:: text

   fn<int> addOne(int n) = n + 1;

   pub fn<int> main() {
       def callback = addOne;
       return callback(41);
   }

The name must identify one non-generic function. A qualified name such
as ``Box<int>.of`` selects a function on a type. A mutable local can take
another function with the same parameter and result types. Copying the
local saves its current target. Calling it selects that target before
evaluating the arguments.

Calls through a function value take all arguments positionally, including
parameters that have defaults on the original declaration. Zero, one, and
multiple results work just as they do for a direct call. See the
`native function-local example <../../../Compiler/Tests/Frontend/Driver/function-locals.co>`_.

Binding arguments
-----------------

Overload resolution uses argument labels, parameter types, generic arguments
and optional parameters. Exact matches take priority over assignable matches
and contextual literal conversions.

An integer argument can supply a ``bool`` parameter when no overload
matches without that conversion. Given ``pick(int)`` and ``pick(bool)``,
``pick(0)`` selects the integer overload and ``pick(false)`` selects the
boolean overload.

Explicit arguments are evaluated in written order, including named
arguments. Omitted defaults follow in parameter order and use names from
their declaring callable. A default can read earlier parameters.
A named argument uses the parameter name followed by ``=``. Positional
arguments precede named arguments. Supplying the same parameter both
positionally and by name produces the `duplicate argument diagnostic
<../../compiler/driver/Diagnostics.rst>`_.

For example, ``span(first = 40)`` below returns 2. The omitted
``last`` uses the value supplied for ``first``. Giving ``last``
explicitly skips its default expression.

.. code-block:: text

   fn<int> span(int first, int last ?: first + 2) = last - first;

In a `pipeline <Pipelines.rst#evaluation-order>`_, Cloth evaluates the
input before the receiver and the written arguments. In
``read() |> process(context(), _)``, ``read()`` runs first and supplies
the second argument.

A base class declares a virtual method with ``pub virtual mt``. A derived
class can supply a different body with ``pub override mt``. Calls use the
parameter labels and defaults from the original virtual declaration.

Variadic parameters
-------------------

Write ``T... name`` to declare a variadic parameter. The function receives
an ordinary ``T[]`` array. Passing an array literal, a compatible fixed-size
array, or an existing growable array supplies its elements as one argument.
When the parameter comes last, the caller can also supply individual
elements. An empty call to ``sum`` supplies an empty integer array.

.. code-block:: text

   pub fn<int> sum(int... numbers) {
       int total = 0;
       for (int num <- numbers) total += num;
       return total;
   }

   pub fn<bool> add(int... numbers, int expected) = sum(numbers) == expected;

``sum(1, 2, 3, 4)`` and ``sum([1, 2, 3, 4])`` both return 10.
``add([10, 11, 12], 33)`` returns true. A variadic parameter followed by
another parameter takes one array argument, even when the caller names the
following parameter. For an empty group, write ``add([], 0)``.

A named variadic argument takes the whole array, as in ``sum(numbers = [3, 4])``.
A declared ``?:`` default takes effect on omission. An explicit ``[]`` passes
an empty array. A single positional argument that fits the whole array binds
directly. This allows ``sum(numbers)`` to forward the array inside ``add``.
With ``f(int prefix ?: 0, int... values)``, ``f(1, 2, prefix = 3)``
collects ``[1, 2]`` and sets ``prefix`` to 3.

Overloads that bind the written arguments directly take priority over those
that collect elements. ``T...`` and ``T[]`` denote the same parameter type
for overload declarations. Calls through a function value take one array
for that parameter. See the `runnable variadic example
<../../../Compiler/Tests/Frontend/Driver/Inputs/variadic_parameters/main.co>`_.

Return values and bindings
--------------------------

A function can return zero, one, or several ordered values. Falling through
the closing brace of a function with declared results is an error. When a
conditional is used as a value, each continuing arm must produce the same
number of results with compatible types. An arm that returns from the
function contributes no values to the conditional.

A call can stand alone as a statement. A ``void`` helper returns at the
end of its block or at a bare ``return``. Here ``touch()`` returns to
``main``, which returns 7.

.. code-block:: text

   pub fn<int> main () {
       int answer = 42;
       answer = 7;
       touch();
       return answer;
   }

   fn<void> touch() {}

A call that returns several results can supply an entire declaration,
assignment or `grouped update <../statements/Bindings.rst#grouped-updates>`_.
For example, if ``velocity()`` returns two integers, ``x, y += velocity();``
calls it once and adds one result to each coordinate. Each expression
in a comma-separated list must supply a single value. To discard a
position with ``_``, see `Receiving several results
<../statements/Bindings.rst#receiving-several-results>`_.
A block initializer can also provide its results on each read. See
`Deferred bindings <../statements/Bindings.rst#deferred-bindings>`_.

Constructors
------------

An ordinary ``::new`` expression selects an accessible constructor overload.
The class header declares the primary constructor. Any code that can access
the class can call its primary constructor with matching arguments. A public
class can be constructed from an importing file, a file-private class from
anywhere in its file, and a private nested class from within its enclosing
type. Each stored field and each secondary constructor has its own visibility.

Each ``Type name`` in the class header declares a final instance field
initialized from that argument. The field is private to the class by
default. An instance method can read it as ``name`` or ``self.name``.
Write ``pub Type name`` to allow reads from outside the class, or group
several public fields inside ``pub { ... }``. For example, these classes
both expose final ``x`` and ``y`` fields.

.. code-block:: text

   typedef<class> Point(pub int x, pub int y);
   typedef<class> Size(pub { int x, int y });

   fn<int> width(Size size) = size.x;

A public group occupies its place in the parameter list. Commas separate
its fields, and parameters after the group have their own visibility.
Named arguments and ``?:`` defaults work across group boundaries.
Use ``def<Type> name`` to declare a mutable header field, with the same
visibility choices. If a body field previously copied a same-named
parameter, declare that field once in the header. See the
`runnable constructor example
<../../../Compiler/Tests/Frontend/Driver/class-header-fields.co>`_.

A secondary constructor delegates to the primary constructor of its own class.
Both operate on the same instance. The primary constructor runs the
selected base constructor, stores its own header fields, then evaluates
its body field initializers in declaration order. An initializer can read
constructor inputs, accessible inherited fields, and earlier fields of the
same instance. The secondary constructor body can use the fully initialized
``self`` after delegation. For the lifetime of the resulting reference,
see `Object ownership <../objects/Ownership.rst>`_.
