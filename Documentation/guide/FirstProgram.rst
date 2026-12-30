.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Run your first Cloth program
============================

Open a terminal in the directory where you keep your projects. Ask Shuttle
to create a project called ``hello``, then build and run it.

.. code-block:: sh

   shuttle init hello
   shuttle run hello

Look for ``Hello, world!`` in the output. The line
``Process finished with exit code: 0`` comes from Shuttle. A zero exit code
means the program finished successfully.

Open ``hello/src/main.co`` in your editor.

.. code-block:: text

   using std::console;

   pub fn main() {
       std::println("Hello, world!");
   }

Cloth starts at ``main``. The keyword ``fn`` declares a function, and ``pub``
makes it visible outside this file. The empty parentheses tell you that
``main`` takes no arguments.

There’s one statement between the braces. It calls ``std::println``, which
prints the text between the quotes and starts a new line. The semicolon ends
the statement. You can use ``println`` here because the first line imports the
``std::console`` component.

Change ``world`` to your name, save the file and run ``shuttle run hello``
again. Shuttle rebuilds the program for you.

Keep your terminal in the directory that contains ``hello``. In the next few
chapters you’ll replace the contents of ``hello/src/main.co`` each time you
try a new program.

Shuttle also created ``hello/build.k``. That file tells it where to find
``main.co``. See `creating a project <../shuttle/Init.rst>`__ for the file’s
contents.

`Next — Read a name <Values.rst>`__

`The Cloth guide <index.rst>`__
