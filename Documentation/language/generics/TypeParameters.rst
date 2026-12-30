.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type parameters
===============

Declare a type parameter after the name of a function, method or type.
Here the two uses of ``T`` in ``twice`` give the parameter and the result
the same type. Passing an ``int<8>`` keeps the result eight bits wide.
The standard library prelude brings ``Number`` into scope.

.. code-block:: text

   fn<T> twice<T: Number>(T value) = value + value;
   fn<int<8>> narrow(int<8> value) = twice(value);

Each call uses its own concrete type.
For example, ``twice<int<12>>(21)`` returns 42, and
``twice<unsigned int<8>>(150)`` returns 44 after eight-bit addition.
A class that implements the ``Number`` interface can supply
its own ``+`` for the same call. For a complete executable, see the
`specialization example <../../../Compiler/Tests/Frontend/Driver/Inputs/generic-specialization.co>`_.

A `bound <Bounds.rst>`_ specifies what operations a type parameter
supports. A `type argument <TypeArguments.rst>`_ supplies its concrete
type at a use of the declaration.

`Generics <index.rst>`__
