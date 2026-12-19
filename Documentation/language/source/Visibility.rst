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
A class's primary constructor is accessible wherever the class is visible.
Fields in class and enum headers are private by default. Put ``pub`` before
a field or wrap a comma-separated group of fields in ``pub { ... }`` to expose
them. See `Constructors <../expressions/Calls.rst#constructors>`_ and
`Enum payload fields <../types/Declarations.rst#enums>`_.

Inside a function or method, parameters and local bindings take precedence
over members and file-level names.

.. _namespace-blocks:
.. _importing-a-module:
.. _importing-from-a-namespace:
.. _public-imports:
.. _standard-library-components:
.. _standard-library-prelude:

For namespace blocks, imports across files, and the standard library
prelude, see `Namespaces and imports <Namespaces.rst>`_.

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
``char``, ``string``, `enums <../types/Declarations.rst#enums>`_, and
`numeric ranges <../expressions/Operators.rst#ranges-and-membership>`_.
Initializers can use literals, enum cases, other constants,
built-in arithmetic, comparisons, type tests, string concatenation, and
`size and limit queries <../expressions/Access.rst#data-providers>`_.
An ``if`` expression can choose a constant for the compilation target.

.. code-block:: text

   const usize WORD_BITS = if (usize::size == 8) 64 else 32;
   const bool HAS_SIZE_TYPE = WORD_BITS is usize;

The compiler checks the types of all arms. It evaluates conditions in
order until one succeeds, then evaluates only the chosen arm. That arm
must supply a single constant expression.

The compiler reports integer arithmetic errors and non-finite floating-point
range endpoints only in expressions the initializer evaluates. This rule
also covers the right operand of ``&&`` and ``||``.

.. code-block:: text

   const bool READY = true || (1 % 0 == 0);
   const int VALUE = if (READY) 42 else 1 / 0;

Here ``READY`` is true and ``VALUE`` is 42. Both zero divisors are skipped.
Changing ``true`` to ``false`` makes the remainder run and reports ``C3050``.
An unknown name or a type mismatch in a skipped expression still fails
the check. See the `runnable constant example
<../../../Compiler/Tests/Frontend/Driver/Inputs/constants/main.co>`_.

For a range constant, give ``Range<T>`` a concrete integer or floating-point
endpoint type. Both the range syntax and a brace initializer work.

.. code-block:: text

   const Range<int> VALUES = 13..16;
   const Range<int> CLOSED = {13, 15, true};
   const bool HAS_LAST = CLOSED.end is VALUES;

``HAS_LAST`` is true. You can read ``start``, ``end``, and ``inclusive`` in
other constants. The fields of a constant are read-only. Assign the range
to a mutable local to change a copy. See the `exported ranges
<../../../Compiler/Tests/Frontend/Driver/Inputs/constants/Bounds.co>`_ and the
`program that imports them <../../../Compiler/Tests/Frontend/Driver/Inputs/constants/ranges.co>`_.

A call to an ordinary function requires a runtime binding. Inside a
function, ``string version := readVersion();`` captures its result in an
immutable local.

Public declaration blocks
-------------------------

At file scope or inside a namespace, struct, enum, class, or interface, write ``pub { ... }``
to make each direct declaration public. You can mix blocks with individual
modifiers in the same file. See the examples of
`grouped struct fields <../types/Declarations.rst#structs>`_ and
`grouped enum cases <../types/Declarations.rst#enums>`_.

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
`module and interface example <../../../Compiler/Tests/Frontend/Semantic/Inputs/modules/counters.co>`_.

Declarations keep their order and belong to the enclosing file, namespace, or type.
Each child takes its usual terminator. The block ends at its closing
brace. Empty and nested public blocks are valid, and a child can also
carry its own ``pub``. Put every ``using`` import before the first
file-level declaration or public block, including an empty block.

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
