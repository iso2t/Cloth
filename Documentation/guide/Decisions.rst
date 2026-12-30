.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Stop before greeting an empty name
==================================

Suppose you’re printing badges for an event. A name is now required. If
someone leaves it blank, print a message and tell the calling shell that the
program failed.

The previous ``if`` chose a string. This one decides whether to run a block of
statements. Giving ``main`` the result type ``int`` lets you return an exit
code.

.. code-block:: text

   using std::console;

   pub fn<int> main() {
       string name := std::input("Name? ") ?: "";
       if (name.isBlank()) {
           std::eprintln("Please enter a name.");
           return 1;
       }
       std::println(#"Hello, {name}!");
       return 0;
   }

Run ``shuttle run hello`` and press Enter. ``std::eprintln`` writes
``Please enter a name.`` to standard error. Then ``return 1;`` ends ``main``
before it can print a greeting. Type a name on the next run and you’ll get a
greeting and exit code 0.

To see the exit code in a POSIX shell, run ``echo $?`` immediately after the
program finishes. In PowerShell, use ``$LASTEXITCODE``.

What if the caller only needs the exit code? Drop the message and put the
condition after the ``return``.

.. code-block:: text

   using std::console;

   pub fn<int> main() {
       string name := std::input("Name? ") ?: "";
       return 1 |name.isBlank()|;
       std::println(#"Hello, {name}!");
       return 0;
   }

The condition between the pipes is a `guard <../language/guards/Jumps.rst>`__.
Read the line as “return 1 if the name is blank.” Cloth checks the guard
first. If it’s false, execution continues with the next statement.

See `conditionals <../language/control-flow/Conditionals.rst>`__ for both
forms of ``if`` and `exit status
<../compiler/driver/EntryPoint.rst#exit-status>`__ for the values a shell can
receive.

`Next — Greet several people <Lists.rst>`__

`The Cloth guide <index.rst>`__
