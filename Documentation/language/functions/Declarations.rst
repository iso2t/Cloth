.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Function declarations
=====================

Write ``fn``, the result type in angle brackets, the function name and the
parameters in parentheses. Keep the parentheses even when the function takes
no arguments.

.. code-block:: text

   fn<int> square(int n) = n * n;

   fn<int> distance(int a, int b) {
       if (a < b) return b - a;
       return a - b;
   }

Both functions return an integer. ``square(3)`` returns ``9`` and
``distance(3, 8)`` returns ``5``.

Function bodies
---------------

In ``square``, the expression after ``=`` gives the result. End an
expression body with a semicolon.

In ``distance``, the braces enclose a block of statements. Each ``return``
exits the function with a result. The closing brace ends the declaration.

Omit the result type or write ``fn<void>`` for a function with no
result. For several results, list the types in order, as in
``fn<int, int>``. See `Return values <ReturnValues.rst>`_.

Names and visibility
--------------------

A top-level function is private to its file unless exported with ``pub``.
To call a public function in another file, import its name or write a
`fully qualified name <../names/NameResolution.rst#fully-qualified-names>`_
such as ``std::console#input()``.

A `generic function <../generics/index.rst>`_ declares type parameters
after its name. In ``fn<T> identity<T>(T value) = value;``, the first
``<T>`` describes the result and the second declares the type parameter.

Use ``mt`` for an `instance method <../objects/Methods.rst>`_. For a
binding to a C function, see `Calling C functions
<../../compiler/driver/C.rst>`_.

`Functions <index.rst>`__
