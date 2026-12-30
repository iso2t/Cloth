.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Types
=====

A type determines which values a variable can hold and which operations
are available on those values. For example, ``int`` holds an integer,
``int?`` can also hold ``null``, and ``int[]`` holds an array of integers.

Values
------

* `Integers and pointer-sized integers <Integers.rst>`__
* `Floating-point formats and rounding <FloatingPoint.rst>`__
* `Booleans <Booleans.rst>`__
* `Characters <Characters.rst>`__
* `Strings <Strings.rst>`__
* `Nullable types and fallback values <Nullable.rst>`__
* `Arrays <../arrays/index.rst>`__
* `User-defined types <../declarations/index.rst>`__

Storage and calls
-----------------

* `References <References.rst>`__
* `Pointers <Pointers.rst>`__
* `Function types <FunctionTypes.rst>`__
* `Inferring local types <Inference.rst>`__
* `Generic types and functions <../generics/index.rst>`__

Other built-in types
--------------------

Use ``void`` for an empty result list, as in ``fn<void> reset() {}``.

``Object`` is the root class. A parameter of type ``Object`` accepts an
instance of any class. See `Object ownership <../ownership/index.rst>`_.

A ``typeinfo`` value describes a type. For example, ``int<12>::type::width``
gives 12. See `Type information <../expressions/TypeInformation.rst>`_ for
queries about widths, array rank and extents.

The standard library defines ``Range<T>``, a struct with two numeric
endpoints and a flag indicating whether the end is included. The prelude
makes it available in every file. See `Ranges and membership
<../operators/Membership.rst>`_.

`Language reference <../index.rst>`__
