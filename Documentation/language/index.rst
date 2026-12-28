.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth language reference
========================

Check a source file with ``cloth --src file.co``. For the types and operations
you can compile and link into an executable, see `Native object support
<../compiler/driver/Objects.rst#source-checks-and-native-code>`_.

.. _names-and-functions:

Source files and functions
--------------------------

* `Source files, comments, and literals <source/Source.rst>`_
* `Namespaces and imports <source/Namespaces.rst>`_
* `Names and visibility <source/Visibility.rst>`_
* `Function calls, arguments, and return values <expressions/Calls.rst>`_
  and `function and method guards <expressions/Calls.rst#function-and-method-guards>`_

Types
-----

* `Primitive and nullable types <types/Types.rst>`_
* `Array types, indexing, and copying <types/Arrays.rst>`_
* `Struct, enum, class, and interface declarations <types/Declarations.rst>`_
  and `struct and class guards <types/Declarations.rst#struct-and-class-guards>`_
* `Generic types, calls, and bounds <types/Generics.rst>`_

Objects
-------

* `Object ownership and deletion <objects/Ownership.rst>`_ and
  `thread boundaries <objects/Ownership.rst#thread-boundaries>`_
* `Named states and transitions <objects/States.rst>`_ and
  `state guards <objects/States.rst#state-guards>`_

Expressions and statements
--------------------------

* `Local bindings and assignment <statements/Bindings.rst>`_,
  `declaration guards <statements/Bindings.rst#numeric-binding-constraints>`_, and
  `assignment guards <statements/Bindings.rst#assignment-guards>`_
* `Operators, arithmetic, conversions, and equality <expressions/Operators.rst>`_
* `Pipeline expressions <expressions/Pipelines.rst>`_ pass a value to a
  call, conversion or match with ``|>`` and ``_``.
* `Reading bit slices <expressions/Operators.rst#reading-integer-and-floating-point-bits>`_
  and `writing bit slices <expressions/Operators.rst#writing-integer-and-floating-point-bits>`_
  on integers and floats
* `Member access, data providers, and type information <expressions/Access.rst>`_
* `Console functions, exit, and primitive methods <expressions/Builtins.rst>`_
* `Control flow <statements/ControlFlow.rst>`_ covers conditionals,
  `match expressions and statements <statements/ControlFlow.rst#match-expressions-and-statements>`_,
  `loop guards <statements/ControlFlow.rst#loop-guards>`_, ``break``,
  ``continue``, and `jump guards <statements/ControlFlow.rst#jump-guards>`_.
  For ``operator foreach()``, see
  `Collection iteration <statements/ControlFlow.rst#collection-iteration>`_.
