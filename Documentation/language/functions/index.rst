.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Functions
=========

A function accepts arguments and can return one or more values. Declare
it with ``fn`` and call it by writing its name followed by parentheses.

.. code-block:: text

   fn<int> add(int a, int b) = a + b;

The call ``add(2, 3)`` returns ``5``. The parameters ``a`` and ``b``
name the two integers inside the function.

Declaring a function
--------------------

* `Function declarations <Declarations.rst>`__ cover names, bodies and result types.
* `Parameters <Parameters.rst>`__ can have default values or be read-only.
* `Variadic parameters <Variadics.rst>`__ accept a group of values as an array.

Calling a function
------------------

* `Arguments <Arguments.rst>`__ can be positional or named. Their order affects evaluation.
* `Return values <ReturnValues.rst>`__ can be used separately or received together.
* `Overload resolution <Overloading.rst>`__ determines which declaration a call selects.
* `Function values <FunctionValues.rst>`__ let a program store a function and call it later.

Related topics
--------------

* `Methods and functions on a type <../objects/Methods.rst>`__
* `Function and method preconditions <../guards/Preconditions.rst>`__
* `Passing ownership <../ownership/Parameters.rst>`__
* `Generic functions <../generics/index.rst>`__

`Language reference <../index.rst>`__
