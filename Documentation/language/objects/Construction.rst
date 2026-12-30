.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Constructors
============

Write ``Type::new(arguments)`` to create an instance. For an empty
argument list, both ``Type::new`` and ``Type::new()`` are valid.
The constructor can also be selected through ``self`` or a type
parameter with a `constructor bound <../generics/Bounds.rst>`_.

The class header declares the primary constructor. For example,
``typedef<class> Point(pub int x, pub int y);`` lets you construct a point
with ``Point::new(3, 4)``.

Anyone who can access the class can call its primary constructor with
matching arguments. A public class is accessible to importing files, a
file-private class within its file and a private nested class within its
enclosing type. Stored fields and secondary constructors each have their own
visibility. A call to ``::new`` selects an accessible overload.

Delegation and initialization order
-----------------------------------

A secondary constructor delegates to the primary constructor of its own
class. Both operate on the same instance. The primary constructor runs the
selected base constructor, stores its own header fields and then initializes
the fields declared in the body, in declaration order.

An initializer can read constructor inputs, accessible inherited fields and
earlier fields of the same instance. Once the primary constructor finishes,
the secondary constructor can use the fully initialized ``self``. For the
lifetime of the resulting reference, see `Object ownership
<../ownership/index.rst>`_.

See `Fields <Fields.rst>`_ for how constructor parameters declare
fields and `Initial states <../states/InitialStates.rst>`_ for the states
visible during construction.

`Objects <index.rst>`__
