.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Function types
==============

A function value carries its parameter types and its ordered result
types. Use ``def`` to infer that type from a named function. A mutable
binding can hold a different function with the same signature.

.. code-block:: text

   fn<int> triple(int n) = 3 * n;
   fn<int> negate(int n) = -n;

   pub fn<int> main() {
       def change = negate;
       change = triple;
       return change(4);
   }

The result is ``12``. A function returning two integers cannot replace
``triple`` because its result list has a different length.
See `Function values <../functions/FunctionValues.rst>`_ for argument
rules on an indirect call.

`Types <index.rst>`__
