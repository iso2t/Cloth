.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Function values
===============

Write ``addOne`` to store the function and ``addOne(4)`` to call it. When you
use ``def``, Cloth infers the function’s parameter and result types.

.. code-block:: text

   fn<int> addOne(int n) = n + 1;
   fn<int> doubleValue(int n) = n * 2;

   pub fn<int> main() {
       def operation = addOne;
       def saved := operation;
       operation = doubleValue;
       return saved(4) + operation(4);
   }

The assignment changes only ``operation``. The call ``saved(4)`` still adds
one and returns 5. The call ``operation(4)`` doubles its argument and
returns 8. The program returns their sum, 13.

Choosing a function
-------------------

The name must identify a single non-generic function. To select a
function declared on a type, qualify the name, as in ``Box<int>.of``.
A mutable local can receive another function with the same parameter and
result types.

Indirect calls
--------------

Cloth selects the stored function before evaluating the arguments.
Supply every argument positionally, including parameters that have
`defaults <Parameters.rst#default-values>`_ on the declaration. For a
`variadic parameter <Variadics.rst>`_, pass one array. The call produces
the same results and checks the same preconditions as a direct call.

`Functions <index.rst>`__
