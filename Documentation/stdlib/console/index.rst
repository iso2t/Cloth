.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Console input and output
========================

Import ``std::console`` to read and write text. This program writes
``ready`` followed by a newline to standard output.

.. code-block:: text

   using std::console;

   pub fn main() {
       std::println("ready");
   }

* `Writing to a stream <Output.rst>`__ with ``print``, ``println``, ``eprint`` and ``eprintln``.
* `Reading a line <Input.rst>`__ with ``input``, including blank lines and end of input.

`Standard library <../index.rst>`__
