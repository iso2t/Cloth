.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Read a name
===========

So far you’ve had to edit the program to change the name. Let’s ask the
person running it instead. Replace ``hello/src/main.co`` with this program.

.. code-block:: text

   using std::console;

   pub fn main() {
       string name = std::input("What is your name? ") ?: "";
       std::println(#"Hello, {name}!");
   }

Run ``shuttle run hello`` and type ``Ada`` at the prompt. You should see
``Hello, Ada!``. Run it again and press Enter without typing anything. This
time you get ``Hello, !``.

Read ``string name = ...`` as “store the text on the right in a variable
called ``name``.” The ``#`` before the opening quote in ``#"Hello, {name}!"``
tells Cloth to insert the value of ``name`` between the comma and the
exclamation mark.

``std::input`` returns a ``string?``. That means you get either a line of text
or the special value ``null``. If input ends before a line arrives,
``std::input`` returns ``null`` and ``?:`` supplies the empty string ``""``.

Pressing Enter gives you an empty string directly. It’s a real value, so
even changing the fallback to ``"guest"`` would still give you ``Hello, !``.
To handle blank names, we need to check the text itself.

See `input <../stdlib/console/Input.rst>`__ and
`nullable values <../language/types/Nullable.rst>`__.

`Next — Write a greeting function <Functions.rst>`__

`The Cloth guide <index.rst>`__
