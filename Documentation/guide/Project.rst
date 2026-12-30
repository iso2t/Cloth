.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Put the badge printer in a module
=================================

Put ``badge`` in its own module so other programs can use the same badge
format. For the first time, you’ll run Shuttle **inside** ``hello``. From the
directory where you ran ``shuttle run hello``, enter the project and create
the module.

.. code-block:: sh

   cd hello
   shuttle init --module Badges

Shuttle creates ``Badges/module.k`` and writes an example function to
``Badges/src/api.co``. Replace the contents of ``Badges/src/api.co`` with this
public function.

.. code-block:: text

   pub fn<string> badge(int number, string name) |number > 0| =
       #"{number}. {name}";

Open ``build.k``. Shuttle has added ``include "Badges"`` so it can find the
module. Give the executable target a body and put ``uses "Badges"`` inside
it. The complete file should look like this.

.. code-block:: text

   project "hello" version="0.1.0" {
       include "Badges"
       target "executable" entry="src/main.co" {
           uses "Badges"
       }
   }

Replace ``src/main.co`` with the program below. The first line imports just
``badge`` from ``Badges``. In the first loop, ``guests`` starts as an empty
array and ``append`` adds each name we want to keep. The second loop gives the
remaining guests consecutive numbers.

.. code-block:: text

   using Badges: badge;
   using std::console;

   pub fn main(string[] args) {
       string[] guests = [];
       for (string name <- args) {
           continue |name.isBlank()|;
           guests.append(name.trim());
       }

       int count = 0;
       for (string name <- guests) {
           count += 1;
           std::println(badge(count, name));
       }
       std::println(#"Guests: {count}");
   }

Run the program from inside ``hello``.

.. code-block:: sh

   shuttle run -- " Ada " "" Lin

The empty name is skipped. Standard output contains three lines.

.. code-block:: text

   1. Ada
   2. Lin
   Guests: 2

Try changing ``#"{number}. {name}"`` in ``Badges/src/api.co`` to
``#"{name} (guest {number})"``. Run the same command. The first line should
now read ``Ada (guest 1)``. You’ve changed the badge format without editing
``main``.

For details on how the list grows, see `growable arrays
<../language/arrays/Growable.rst>`__. To reuse the module in another
project, start with `module manifests <../shuttle/Manifest.rst>`__ and the
`calculator example <../shuttle/Targets.rst>`__, which also builds a
separate library.

`The Cloth guide <index.rst>`__
