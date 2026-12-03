.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Calls and results
=================

Declaring a callable
--------------------

Use ``fn`` at file scope and ``mt`` for a method. List result types in angle
brackets and write each parameter as its type followed by its name. An
expression body starts with ``=`` and ends with a semicolon. A braced
function ends at ``}``. Inside it, a single ``return`` can deliver several
comma-separated results with one terminator, as in ``return low, high;``.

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

.. code-block:: text

   fn<int> shift(int value, opt<int> amount ?: 1) = value + amount;

   typedef<struct> Offset {
       pub int delta;
       pub mt<int> apply(final int value) {
           return shift(amount = delta, value = value);
       }
   }

``shift(4)`` yields 5. ``shift(amount = 3, value = 4)`` yields 7.
``opt<int> amount ?: 1`` provides a default when the caller omits ``amount``.
Write ``final int value`` to prevent reassignment of that parameter.
For a type parameter or an explicit type argument, see `Generic types
and functions <../types/Generics.rst>`_.

Reference parameters
--------------------

A top-level Cloth function can take a writable scalar reference.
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

With ``int n`` as the parameter, the same caller returns 2. A reference
argument must supply writable storage of the exact declared type. A
local reference or a dereference can also supply it. Two reference
arguments can designate the same local, and each write is immediately
visible through both. Arguments are evaluated once in written order.

Given overloads taking ``int`` and ``int&``, a writable integer local
matches both and the call is ambiguous. A literal or immutable integer
selects the value overload. Direct calls through ordinary source imports
also support reference parameters. The compiler reports an error if
you store such a function in a variable or export it from a native
library. See `Local references and pointers
<../statements/Bindings.rst#local-references-and-pointers>`_ and the
`native examples <../../../Tests/Compiler/Driver/storage-references.test>`_.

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

The name must identify one non-generic free function in the current
module or an imported module. A mutable local can take another function
with the same parameter and result types. Copying the local saves its
current target. Calling it selects that target before evaluating the
arguments.

Calls through a function value take all arguments positionally, including
parameters that have defaults on the original declaration. Zero, one, and
multiple results work just as they do for a direct call. See the
`native function-local example <../../../Tests/Compiler/Driver/function-locals.co>`_.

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
and named arguments can be mixed, but each parameter takes at most one
argument. See the `duplicate argument diagnostic
<../../compiler/driver/Diagnostics.rst>`_.

For example, ``span(first = 40)`` below returns 2. The omitted
``last`` uses the value supplied for ``first``. Giving ``last``
explicitly skips its default expression.

.. code-block:: text

   fn<int> span(int first, opt<int> last ?: first + 2) = last - first;

A base class declares a virtual method with ``pub virtual mt``. A derived
class can supply a different body with ``pub override mt``. Calls use the
parameter labels and defaults from the original virtual declaration.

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

To bind several results by position or discard one with ``_``, see
`Receiving several results <../statements/Bindings.rst#receiving-several-results>`_.
A block initializer can also provide its results on each read. See
`Deferred bindings <../statements/Bindings.rst#deferred-bindings>`_.

Constructors
------------

An ordinary ``::new`` expression selects an accessible constructor overload.
A class header takes ``Type name`` for a constructor parameter and
``def<Type> name`` for a parameter stored as a field.
The primary constructor is private. A public secondary constructor gives
outside callers a way to create the class. For example, an empty
``List<int>::new`` calls the public zero-argument constructor, which supplies
an empty array to the private primary constructor. See the `List declaration
<../../../Stdlib/StandardLibrary/src/Collections.co>`_.

A secondary constructor delegates to the primary constructor of its own class.
Both operate on the same instance. The primary constructor runs the
selected base constructor, stores its own header fields, then evaluates
its body field initializers in declaration order. An initializer can read
constructor inputs, accessible inherited fields, and earlier fields of the
same instance. The secondary constructor body can use the fully initialized
``self`` after delegation. For the lifetime of the resulting reference,
see `Object ownership <../objects/Ownership.rst>`_.
