.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Glossary
========

Alias
   A handle that refers to an object without extending its
   `lifetime <ownership/Aliases.rst>`__. In an import, an alias gives
   a declaration or module a `local name <names/Aliases.rst>`__.

Argument
   An expression passed to a `function <functions/Arguments.rst>`__.
   In ``shift(4)`` the argument is ``4``.

Binding
   A name introduced by a `declaration <bindings/Variables.rst>`_. A
   mutable binding can receive another value.

Constraint
   The range of values permitted in a `numeric binding
   <guards/Constraints.rst>`_.

Data provider
   An operation selected with ``::`` that supplies
   `information about a type or value <objects/DataProviders.rst>`_.

Extent
   The length of one dimension of an `array <arrays/Multidimensional.rst>`_.
   The number of dimensions is its *rank*.

Guard
   A condition attached to a declaration or operation. `Where you put
   it <guards/index.rst>`__ determines when Cloth checks it and whether
   a failed check skips the operation or reports an error.

Handle
   A value that identifies a `class instance <declarations/Classes.rst>`__.
   Copying a handle gives you another way to reach the same instance.

Instance
   An individual object created by a `constructor <objects/Construction.rst>`_.
   Several names can refer to the same instance.

Invariant
   A condition on a `struct or class <guards/Invariants.rst>`__.
   For example, an interval can require its lower bound to be at most
   its upper bound whenever Cloth checks the pair.

Move
   A `transfer of ownership <ownership/Moving.rst>`__. After
   ``std::move(book)``, the original binding no longer owns the book.

Owner
   The binding, field, element or temporary responsible for releasing
   a `class instance <ownership/Owners.rst>`__.

Parameter
   A name and type declared by a `function <functions/Parameters.rst>`__.
   In ``fn<int> shift(int value) = value + 1;`` the parameter is
   ``int value``.

Payload
   Data carried by a `state <states/Payloads.rst>`_, an
   `enum case <declarations/Enums.rst>`_ or a
   `variant case <declarations/Variants.rst>`_.

Pointer
   An `address <types/Pointers.rst>`_ stored as a value. Dereferencing
   it accesses the location it designates.

Precondition
   A `requirement <guards/Preconditions.rst>`_ checked on entry to a
   function or method.

Receiver
   The object or value on which a method is called. In ``p.read()``
   the receiver is ``p``.

Reference
   A `second name for a storage location <types/References.rst>`__.
   Assigning to a writable reference changes the value at that location.

State
   A `named condition of an object <states/index.rst>`_ that can carry
   data and supply methods. Several states can be active simultaneously.

Visitor
   An `alias <ownership/Aliases.rst>`__ that gives access to an instance,
   for example the handle you get by reading an element of an
   `owning list <../stdlib/collections/OwningList.rst>`__. A visitor
   becomes invalid when the instance is destroyed.

`Language reference <index.rst>`__
