.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Generic types and functions
===========================

A generic declaration uses type parameters in place of concrete types.
For example, ``fn<T> identity<T>(T value) = value;`` accepts a value and
returns it with the same type.

Choosing types
--------------

* `Declaring type parameters <TypeParameters.rst>`__
* `Supplying type arguments and defaults <TypeArguments.rst>`__
* `Inferring arguments from inputs and results <Inference.rst>`__
* `Restricting types with bounds <Bounds.rst>`__

`Language reference <../index.rst>`__
