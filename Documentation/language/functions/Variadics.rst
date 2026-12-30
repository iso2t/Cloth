.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Variadic parameters
===================

A variadic parameter ``T... name`` receives an array of type ``T[]``. When
it comes last in the parameter list, callers can pass the elements
separately.

.. code-block:: text

   fn<int> sum(int... numbers) {
       int total = 0;
       for (int number <- numbers) total += number;
       return total;
   }

   fn<bool> matches(int... numbers, int expected) = sum(numbers) == expected;

Both ``sum(1, 2, 3)`` and ``sum([1, 2, 3])`` return ``6``. The call
``sum()`` supplies an empty array and returns ``0``.

Passing an array
----------------

You can pass an array literal, a compatible fixed-size array or a growable
array. Cloth uses a single compatible array directly. That’s why ``matches``
can forward all its numbers with ``sum(numbers)``.

Pass one array in each of these cases.

* Another parameter follows the variadic one, as in ``matches([1, 2], 3)``
  or ``matches([], expected = 0)``.
* You use the parameter name, as in ``sum(numbers = [3, 4])``.
* You call through a `function value <FunctionValues.rst>`__.

Omitting the parameter uses its declared default if it has one.
Passing ``[]`` explicitly always gives the function an empty array.

Collecting arguments
--------------------

A named argument can supply an earlier optional parameter while the final
variadic parameter collects the positional arguments. With
``fn f(int prefix ?: 0, int... values) {}``, the call
``f(1, 2, prefix = 3)`` supplies ``3`` for ``prefix`` and ``[1, 2]`` for
``values``.

For `overloading <Overloading.rst>`_, ``T...`` and ``T[]`` denote the same
parameter type. Direct argument binding takes precedence over collection.

`Functions <index.rst>`__
