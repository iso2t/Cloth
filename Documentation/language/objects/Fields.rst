.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Class fields
============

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

A public group occupies its place in the parameter list. Commas
separate its fields. Subsequent parameters keep their own visibility.
Named arguments and ``?:`` defaults work across group boundaries.

Write ``def<Type> name`` for a mutable header field. For example,
``pub def<int> value ?: 0`` declares a public integer field with an
initial value of zero when the caller omits it.

Fields in the body
------------------

A field declared in the class body can read earlier fields and
constructor inputs in its initializer. See `Initialization order
<Construction.rst>`_ and `Ownership of fields
<../ownership/AggregateOwnership.rst>`_. A write may also have to
preserve a `type invariant <../guards/Invariants.rst>`_.

`Objects <index.rst>`__
