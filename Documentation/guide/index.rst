.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

The Cloth guide
===============

You’ll build a command-line guest list. The first version says hello to one
person. The last takes a list of names, skips blank entries and prints a
numbered badge for each guest.

You only need one project, ``hello``. Each chapter gives you a complete
replacement for ``hello/src/main.co`` so you can experiment without having to
undo your changes. Keep your terminal in the directory that contains ``hello``
until the chapter on modules.

Your first program
------------------

* `Set up the tools <Setup.rst>`__
* `Run your first Cloth program <FirstProgram.rst>`__
* `Read a name <Values.rst>`__
* `Write a greeting function <Functions.rst>`__
* `Stop before greeting an empty name <Decisions.rst>`__

Working with several guests
---------------------------

* `Greet several people <Lists.rst>`__
* `Give each guest a badge <Records.rst>`__
* `Choose a greeting with an enum <Choices.rst>`__

Sharing and updating data
-------------------------

* `Keep a running count <Classes.rst>`__
* `Pass the guest book to a new owner <Ownership.rst>`__
* `Update a counter through a reference <References.rst>`__
* `Open and close registration <States.rst>`__

Reusing code
------------

* `Check a badge number <Guards.rst>`__
* `Reuse a function for different types <Generics.rst>`__
* `Put the badge printer in a module <Project.rst>`__

`Cloth documentation <../index.rst>`__
