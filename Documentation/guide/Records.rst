.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Give each guest a badge
=======================

Each guest’s badge needs a number and a name. A ``Badge`` struct lets you pass
both to ``label`` as a single value.

.. code-block:: text

   using std::console;

   typedef<struct> Badge {
       pub int number, pub string name;
   }

   fn<string> label(Badge badge) = #"{badge.number}. {badge.name}";

   pub fn main(string[] args) {
       int count = 0;
       for (string name <- args) {
           continue |name.isBlank()|;
           count += 1;
           Badge badge = {count, name.trim()};
           std::println(label(badge));
       }
   }

Run ``shuttle run hello -- Ada Lin``. You should see ``1. Ada`` and
``2. Lin``.

In ``Badge badge = {count, name.trim()};``, the values in braces fill the
fields in declaration order. On the first pass the fields are ``number = 1``
and ``name = "Ada"``. Both fields are public, so ``label`` can read them as
``badge.number`` and ``badge.name``.

Passing a `struct <../language/declarations/Structs.rst>`__ gives the function
its own copy. If ``label`` changed the number on its copy, the badge in
``main`` would keep its original number.

`Next — Choose a greeting with an enum <Choices.rst>`__

`The Cloth guide <index.rst>`__
