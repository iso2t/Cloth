.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Write a greeting function
=========================

A blank reply should produce ``Welcome, guest!``. Put that decision in a
function called ``greeting``. Then ``main`` can read a name, ask ``greeting``
for the right message and print it.

.. code-block:: text

   using std::console;

   fn<string> greeting(string name) =
       if (name.isBlank()) "Welcome, guest!" else #"Hello, {name}!";

   pub fn main() {
       string name := std::input("Name? ") ?: "";
       std::println(greeting(name));
   }

Run ``shuttle run hello`` twice. A line containing only spaces produces
``Welcome, guest!``. Entering ``Ada`` produces ``Hello, Ada!``.

The function ``greeting`` takes one argument, a ``string`` called ``name``.
The ``<string>`` after ``fn`` tells you that the result is also a string.

The ``=`` after the closing parenthesis introduces the expression that
produces the result. ``name.isBlank()`` is true for an empty string or a
string made up of whitespace. Cloth evaluates only the chosen branch of the
``if``.

In ``main``, ``:=`` means you can’t assign a second value to ``name``. You
could use ``=`` if you wanted to change it later. The parameter called
``name`` in ``greeting`` is a separate variable.

See `function bodies <../language/functions/Declarations.rst>`__ and
`local bindings <../language/bindings/Variables.rst>`__.

`Next — Stop before greeting an empty name <Decisions.rst>`__

`The Cloth guide <index.rst>`__
