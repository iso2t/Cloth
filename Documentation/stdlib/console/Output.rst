.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Writing to a stream
===================

Import the console component with ``using std::console;``. Write
``std::print`` or add ``using namespace std;`` to call ``print`` directly.
The console functions take positional arguments.

Use ``print`` to write text and ``println`` to end it with a newline. Both
functions accept several values of different types and print them in order.
Include any spaces or separators you want in the arguments. For example,
``println("count=", 3, '!')`` writes ``count=3!`` followed by one newline.

The functions use the same ``::str`` formatter as string interpolation. A
null value contributes empty text. An array counts as one value and keeps
its brackets. If a struct's formatter updates a field, only the copy passed
to the console function changes.

Use ``println()`` for a blank line. For example, ``println(true)`` writes
``true`` and ``println([40, 2])`` writes ``[40, 2]``, each with a newline.

Choosing a stream
-----------------

``print`` and ``println`` accept a final ``ConsoleStream`` after the values,
as in ``println("warning ", 3, ConsoleStream.Stderr)``. Omit it to use
``ConsoleStream.Stdout``. Pass ``ConsoleStream.Stderr`` to write to standard
error for that call. To write just a newline to either stream, use
``println(stream)``.

The following program writes ``warning`` to standard error and ``ready``
to standard output.

.. code-block:: text

   using std::console;
   using namespace std;

   fn report(string message, ConsoleStream stream) {
       println(message, stream);
   }

   pub fn<int> main() {
       report("warning", ConsoleStream.Stderr);
       println("ready");
       return 0;
   }

If you always want standard error, use ``eprint`` or ``eprintln``. Both accept
the same printable values. Calling ``eprintln()`` is equivalent to
``println(ConsoleStream.Stderr)``. The two writes below produce one line,
``warning``, on standard error.

.. code-block:: text

   using std::console;

   pub fn<int> main() {
       std::eprint("warn");
       std::eprintln("ing");
       return 0;
   }

Clearing the screen
-------------------

``std::clear()`` writes escape sequences to position the cursor at
the top of the screen and clear the display. It flushes standard output.
When redirecting output to a file, the file receives the escape bytes.

`Console <index.rst>`__
