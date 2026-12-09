.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Names and visibility
====================

A Cloth identifier starts with an ``XID_Start`` character or ``_``, followed
by zero or more ``XID_Continue`` characters. A lone ``_`` is the discard or
placeholder token. Cloth uses the Unicode 18.0.0 UAX #31 profile R1-2 and
compares identifiers case-sensitively in NFC (R4), with no normalization
exclusions. For example, both Unicode spellings of ``café`` resolve to the
same declaration. Diagnostics retain the original source spelling.
See `Unicode Standard Annex #31 <https://www.unicode.org/reports/tr31/tr31-45.html>`_.

By default, top-level declarations are private to their file and members
are private to their declaring type, even when the type is public.
Use ``pub`` on an individual declaration or a group of declarations.

A ``using`` declaration imports public names from another file. The dotted
module path selects a ``.co`` or ``.clib`` file. The compiler searches the
entry file's directory first, then the configured standard library.
Inside a function or method, parameters and local bindings take precedence
over members and file-level names.

File and type constants
-----------------------

Write ``const Type NAME = expression;`` at file scope or inside a class
or struct. The compiler evaluates the initializer when it checks the
declaration. A constant can refer to one declared later in the file or
to an imported constant. Each dependency must have a value before the
constant can be evaluated. A cycle reports ``C3151``.

.. code-block:: text

   pub const string VERSION = "1.0.0";

   pub typedef<class> Packet {
       pub const int HEADER_BYTES = WORD_BYTES ** 3;
       const int WORD_BYTES = 2;
   }

In another file, ``using Build: VERSION, Packet;`` imports the public
names from ``Build.co``. Read ``VERSION`` directly or use
``Packet.HEADER_BYTES`` to get 8. A type constant belongs to its
declaring type and takes no space in an instance. Inside that type,
its unqualified name is also in scope.

Constants accept concrete integer and floating-point types, ``bool``,
``char``, and ``string``. Initializers can use literals, other constants,
built-in arithmetic and comparisons, and string concatenation.
A call to an ordinary function requires a runtime binding. Inside a
function, ``string version := readVersion();`` captures its result in an
immutable local. See the `runnable constant example
<../../../Tests/Compiler/Driver/Inputs/constants/main.co>`_.

Public declaration blocks
-------------------------

At file scope or inside a namespace, struct, class, or interface, write ``pub { ... }``
to make each direct declaration public. You can mix blocks with individual
modifiers in the same file. For grouped fields, see the
`struct example <../types/Declarations.rst#structs>`_.

.. code-block:: text

   fn<int> next() = 0;
   pub {
       fn<int> next(int value) = value + 1;
       typedef<class> Counter {
           def<int> value = 0;
           pub {
               Counter(int initial) : () { self.value = initial; }
               mt<int> read() = self.value;
           }
       }
   }
   pub fn<int> answer(Counter counter) = next(counter.read());

A caller can import ``Counter``, ``answer``, and the one-argument
overload of ``next``. The zero-argument overload is private to the file.
The member block exposes the constructor and ``read``. A caller can
write ``answer(Counter::new(41))`` to get 42. The field ``value`` is
private to the class. See the
`module and interface example <../../../Tests/Compiler/Semantic/Inputs/modules/counters.co>`_.

Declarations keep their order and belong to the enclosing file, namespace, or type.
Each child takes its usual terminator. The block ends at its closing
brace. Empty and nested public blocks are valid, and a child can also
carry its own ``pub``. Put every ``using`` import before the first
file-level declaration or public block, including an empty block.

Importing a module
------------------

Put imports before declarations. Write ``using Tools;`` to bind the module
name and qualify its public functions, constants, and types with ``::``.
For a dotted path such as ``using geometry.points;``, the last component
is the qualifier, as in ``points::Point``. Two different modules need
distinct qualifiers in the same file. Inside an expression, a local
binding with the same name takes precedence for provider and state-method
access.

To use names directly, select them after the colon or use ``*`` for all
public declarations. Both forms can appear in the same file.

.. code-block:: text

   using samples.Tools;
   using std::math;

   fn<int> increment(int x) = Tools::add(x);
   fn<float<64>> root() = std::sqrt(9.0);

The `qualified import example
<../../../Tests/Compiler/Driver/Inputs/qualified-imports/main.co>`_
calls two modules that both export ``sqrt``.

The module ``samples.Tools`` maps to ``samples/Tools.co``.
If both ``.co`` and ``.clib`` match the same
module in the selected directory, the import is ambiguous. Listing a name
twice in one import reports ``C2010``. An ordinary ``using`` makes its
selection available within the importing file. Modules loaded from the
selected standard library resolve their own imports from that library.
A project's own ``math.co`` can therefore supply ``math::sqrt`` while
``std::sqrt`` still comes from the shipped math module.

Standard library components
~~~~~~~~~~~~~~~~~~~~~~~~~~~

Write ``using std::math;`` in the file header to call ``std::sqrt(9.0)``.
The compiler resolves ``std/math.co`` under the selected standard library
root and makes the public members of its ``namespace std`` block available
to the caller. For example, the `math component
<../../../Stdlib/StandardLibrary/src/std/math.co>`_ declares ``std::PI`` this way.

.. code-block:: text

   namespace std {
       pub const float<64> PI = 3.141592653589793;
   }

A component can import another component in its header and use those names
inside its own ``std`` block. Callers import each component they use.
For example, calling ``std::println`` also requires
``using std::console;``. The `library guide <../../../Stdlib/README.rst>`_
lists the available components.

Add ``using namespace std;`` to call ``sqrt(9.0)`` or ``println(3)``
directly. This directive opens the components imported by the same file.
It also works for a visible user namespace, as in
``using namespace geometry::points;``. Two different declarations that
would acquire the same file-level name report ``C3104``. A selected import
such as ``using std::math: sqrt;`` makes just ``sqrt`` available both
directly and through ``std``.

Public imports
~~~~~~~~~~~~~~

Write ``pub using std::math: PI, sqrt;`` in a file header to make those names
available to that file's importers. ``pub using std::collections: *;`` exports
every public name from the module. Both forms refer to the original
declarations, so type identity, overloads, and parameter defaults carry
through. To select from a namespace in another file, qualify the module
name as in ``pub using Geometry::std::math: square;``.

Namespace blocks
----------------

Group declarations in a named scope with ``namespace``. Use ``::`` between
path components and before the declaration you want to use.

.. code-block:: text

   namespace std::math {
       pub fn<int> square(int value) = value * value;
   }

   pub fn<int> main() = std::math::square(6);

This program returns 36. The same file can reopen ``std::math`` to add
declarations or overloads. Writing ``namespace std { namespace math { ... } }``
opens the same scope. Inside a block, an unqualified name resolves in the
innermost namespace first, followed by its enclosing namespaces and the file.

Namespace members follow file visibility rules. Code in the same file
can use private members. Mark a member ``pub`` to expose it to importers.
If ``Geometry.co`` defines the namespace above, ``using Geometry: std;``
lets another file call ``std::math::square(6)``. With ``using Geometry;``,
the call is ``Geometry::std::math::square(6)``. Each module owns its own
namespace declarations. See the `Geometry module
<../../../Tests/Compiler/Driver/Inputs/namespace-blocks/Geometry.co>`_ and
its `caller <../../../Tests/Compiler/Driver/Inputs/namespace-blocks/main.co>`_.

A leading ``::`` in a header import selects a namespace declared in the
same file. Adding ``pub using ::std::math: square;`` to the header of
``Geometry.co`` also makes ``Geometry::square(6)`` available to its callers.

Standard library prelude
------------------------

When a build selects a standard library, ``std/prelude.co`` supplies
default names to every source file. Its header imports select public names
from other modules. Public declarations in the prelude itself are also visible.
Local declarations and explicit imports take precedence over prelude names.
With a library that omits the prelude, a file can still select names with
ordinary ``using`` imports.

The shipped prelude selects ``Number`` and ``Constrained`` from ``std::numeric``,
so a bound such as ``T: Number`` works throughout the program. Import
``std::console`` in each file that calls ``std::println``.
See the `prelude declaration <../../../Stdlib/StandardLibrary/src/std/prelude.co>`_.

Member visibility
-----------------

Use a dotted name such as ``Outer.Inner`` for a visible nested type. A
public declaration must also expose types that its callers can name.
A public function with a private result type reports ``C3117``.

A positional struct literal initializes fields in declaration order. Each
field must be accessible where the literal appears. A struct's own method
can initialize its private fields. A free function in the same file can
use a positional literal only if all the fields are public.

Mark a state declaration or attachment ``pub`` so callers outside the class
can name that state in a test or transition. For initial states, payloads,
and the visibility of a separate state definition, see `Named states
<../objects/States.rst#declaring-and-attaching-states>`_.

A class method that implements a public interface requirement must itself
be public. If the interface declares the method without a body,
the class can supply the first body with either ``pub mt`` or
``pub override mt``. A class method that replaces an inherited interface
body introduced by ``= default`` must use ``override``.
A derived class can satisfy an interface it adds with a matching public
method inherited from its base.
