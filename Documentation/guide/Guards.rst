.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Check a badge number
====================

Go back to the list of names. The first badge should be number 1, and no
caller should ever request badge 0. Put that requirement on the function
that formats a badge so it applies wherever the function is called.

.. code-block:: text

   using std::console;

   fn<string> badge(int number, string name) |number > 0| =
       #"{number}. {name}";

   pub fn main(string[] args) {
       int count = 0;
       for (string name <- args) {
           continue |name.isBlank()|;
           count += 1;
           std::println(badge(count, name.trim()));
       }
   }

Run ``shuttle run hello -- Ada "" Lin``. Ada gets number 1 and Lin gets
number 2. There are two pairs of pipes in this program. Their positions
matter.

On ``continue``, the condition decides whether to skip the rest of this pass
through the loop. The empty name never gets a number.

On ``badge``, the condition is a *precondition*. Every call must meet it. Try
replacing ``count`` with ``0`` in the call to ``badge``. The compiler can see
that ``0 > 0`` is false and rejects the call. If the number is only known when
the program runs, a failed check stops the program before the function body
runs.

See `preconditions <../language/guards/Preconditions.rst>`__ and
`guarded jumps <../language/guards/Jumps.rst>`__.

`Next — Reuse a function for different types <Generics.rst>`__

`The Cloth guide <index.rst>`__
