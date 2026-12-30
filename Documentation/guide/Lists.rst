.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Greet several people
====================

It’s tedious to run the program once for each guest. Pass all the names on
the command line and let a loop process them.

Shuttle passes everything after ``--`` to ``main``. The parameter
``string[] args`` holds those arguments in order, as an array of strings.

.. code-block:: text

   using std::console;

   pub fn main(string[] args) {
       int count = 0;
       for (string raw <- args) {
           string name := raw.trim();
           continue |name.isEmpty()|;
           count += 1;
           std::println(#"{count}. Hello, {name}!");
       }
       std::println(#"Guests: {count}");
   }

Try three arguments, with extra spaces around the first name and an
empty string in the middle.

.. code-block:: sh

   shuttle run hello -- " Ada " "" Lin

The program prints ``1. Hello, Ada!`` and ``2. Hello, Lin!`` on separate
lines, followed by ``Guests: 2``.

Read ``for (string raw <- args)`` as “for each string ``raw`` in ``args``.”
The first time around, ``raw`` is ``" Ada "``. The call to ``trim()`` strips
the spaces at both ends. The guard on ``continue`` is false, so ``count += 1``
increases the count from 0 to 1.

On the second pass, ``name`` is empty. The guarded ``continue`` skips
straight to the next guest. That’s why Lin gets number 2.

You can also read the first argument directly as ``args[0]``, provided there
is one. Try ``shuttle run hello`` with no names. The loop runs zero times and
the program prints ``Guests: 0``.

See `array traversal <../language/control-flow/Iteration.rst>`__ and
`text methods <../stdlib/primitive/index.rst>`__.

`Next — Give each guest a badge <Records.rst>`__

`The Cloth guide <index.rst>`__
