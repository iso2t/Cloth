.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Visibility
==========

Top-level declarations are private to their file by default. Members are
private to their declaring type, even when the type is public. Mark a
declaration or a group of declarations ``pub`` to make it visible outside
that scope.

A class’s primary constructor is accessible wherever the class is visible.
The fields in a class or enum header are private by default. To expose them,
write ``pub`` before a field or group fields in ``pub { ... }``. See
`Constructors <../objects/Construction.rst>`_ and `Enum payload fields
<../declarations/Enums.rst>`_.

Public declaration blocks
-------------------------

At file scope or inside a namespace, struct, enum, class, or interface, write ``pub { ... }``
to make each direct declaration public. You can mix blocks with individual
modifiers in the same file. See the examples of
`grouped struct fields <../declarations/Structs.rst>`_ and
`grouped enum cases <../declarations/Enums.rst>`_.

.. code-block:: text

   fn<int> next() = 0;
   pub {
       fn<int> next(int value) = value + 1;
       typedef<class> Counter {
           def<int> value = 0;
           pub {
               Counter(int initial) : () { value = initial; }
               mt<int> read() = value;
           }
       }
   }
   pub fn<int> answer(Counter counter) = next(counter.read());

A caller can import ``Counter``, ``answer``, and the one-argument
overload of ``next``. The zero-argument overload is private to the file.
The member block exposes the constructor and ``read``. A caller can
write ``answer(Counter::new(41))`` to get 42. The field ``value`` is
private to the class.

A public block keeps its declarations in the surrounding scope and in their
original order. End each declaration as usual. The block itself ends at the
closing brace. You can nest public blocks, leave one empty or mark an
individual declaration inside it ``pub``. Put imports before the first
public block, even if it’s empty.

Member visibility
-----------------

Use a dotted name such as ``Outer.Inner`` for a visible nested type. Callers
must be able to name the types in a public signature. For example, a public
function that returns a private type causes ``C3117``.

A positional struct literal initializes fields in declaration order. Each
field must be accessible where the literal appears. A struct's own method
can initialize its private fields. A free function in the same file can
use a positional literal only if all the fields are public.

Mark a state declaration or attachment ``pub`` so callers outside the class
can name that state in a test or transition. For initial states, payloads,
and the visibility of a separate state definition, see `Named states
<../states/DeclaringStates.rst>`_.

A class method that implements a public interface requirement must itself
be public. If the interface declares the method without a body,
the class can supply the first body with either ``pub mt`` or
``pub override mt``. A class method that replaces an inherited interface
body introduced by ``= default`` must use ``override``.
A derived class can satisfy an interface it adds with a matching public
method inherited from its base.

See also `Identifiers <../lexical/Identifiers.rst>`_ for the spelling
of a name and `Name resolution <NameResolution.rst>`_ for shadowing.

`Names <index.rst>`__
