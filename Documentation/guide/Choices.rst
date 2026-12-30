.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Choose a greeting with an enum
==============================

For a single guest, let the person running the program choose a brief or
formal greeting. The first argument selects the style and the second supplies
the name. Once ``main`` has made the choice, ``greet`` only has to handle the
two cases in the ``Style`` enum.

.. code-block:: text

   using std::console;

   typedef<enum> Style { pub { Brief, Formal; } }

   fn<string> greet(Style style, string name) = style... {
       when .Brief = #"Hi, {name}!";
       when .Formal = #"Welcome, {name}.";
   };

   pub fn<int> main(string[] args) {
       return 1 |args::size != 2|;
       Style style := if (args[0] == "formal") Style.Formal else Style.Brief;
       std::println(greet(style, args[1]));
       return 0;
   }

Run ``shuttle run hello -- formal Ada`` to print ``Welcome, Ada.``. Use
``brief`` in place of ``formal`` to get ``Hi, Ada!``. The ``else`` in ``main``
also chooses ``Brief`` for an unrecognized style.

Try leaving out the name. ``args::size`` is the number of arguments. The
guard returns 1 unless there are exactly two, so the program never tries to
read a missing ``args[1]``.

The three dots in ``style...`` start a match. Each ``when`` supplies the
result for one case. Since ``style`` has type ``Style``, you can write
``.Brief`` for ``Style.Brief`` inside the match.

Add a third case to ``Style`` and run the program again. The compiler points
out that the match doesn’t cover every possibility. Add a ``when`` for the new
case to make the program compile again.

See `enums <../language/declarations/Enums.rst>`__ and
`matching a value <../language/control-flow/Match.rst>`__.

`Next — Keep a running count <Classes.rst>`__

`The Cloth guide <index.rst>`__
