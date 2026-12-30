.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Arguments
=========

An argument is an expression you pass to a function. A positional argument
matches a parameter by its place in the list. To match by name, write the
parameter name followed by ``=`` and the expression.

.. code-block:: text

   fn<int> difference(int left, int right) = left - right;

Each of these calls returns ``7``.

.. code-block:: text

   difference(10, 3);
   difference(10, right = 3);
   difference(right = 3, left = 10);

Matching parameters
-------------------

Put positional arguments first. Named arguments can follow in any order. Each
name must identify a parameter. You can’t pass two values for the same
non-variadic parameter. For example, in ``difference(10, left = 3)``, the
first argument already sets ``left`` to 10. Change the label to ``right`` or
omit the label.

A parameter with a `default <Parameters.rst#default-values>`_ may
precede a required parameter. A positional argument goes to the optional
parameter only if enough arguments remain to fill the required parameters.

.. code-block:: text

   fn<int> price(int fee ?: 2, int cost) = fee + cost;

``price(10)`` supplies ``cost`` and returns ``12``. In ``price(1, 10)``,
the arguments supply both parameters and the result is ``11``.
For a parameter that accepts several values, see
`Variadic parameters <Variadics.rst>`_.

Evaluation order
----------------

Cloth evaluates a method’s receiver first, then the explicit arguments from
left to right, then any omitted defaults in parameter order. Argument labels
affect which parameter gets a value. They never reorder the evaluation of
the expressions.

.. code-block:: text

   using std::console;

   fn<int> mark(int n) {
       std::println(n);
       return n;
   }

   fn<int> total(int a, int b ?: mark(3), int c ?: mark(4)) = a + b + c;

   pub fn main() {
       total(c = mark(1), a = mark(2));
   }

The program prints ``1``, ``2`` and ``3`` on separate lines. The argument for
``c`` runs first, even though ``c`` is the last parameter. The one for ``a``
runs next. Only ``b`` needs its default, so ``mark(3)`` runs last and
``mark(4)`` never runs.

If an argument exits the program, the remaining arguments and defaults never
run.

A `pipeline <../expressions/Pipelines.rst#evaluation-order>`_ evaluates
its input before the receiver and explicit arguments of the next stage.
The selected function checks its `preconditions
<../guards/Preconditions.rst>`_ after the arguments are ready.

Calls to a virtual method use the parameter names and defaults of the
original virtual declaration. Calls through a `function value
<FunctionValues.rst>`_ require all arguments positionally.

`Functions <index.rst>`__
