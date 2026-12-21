.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Run your first Cloth program
============================

Start with ``shuttle`` and ``cloth`` on your ``PATH``. The
`Shuttle setup instructions <../../Shuttle/README.rst#a-first-executable>`_
explain how to build both tools.

1. Run Hello World
------------------

From the directory where you keep your projects, create a project named
``hello`` and run it. The first command creates the project files. The
second builds the program and starts it.

.. code-block:: sh

   shuttle init hello
   shuttle run hello

The program prints the greeting to standard output. Shuttle prints the
exit code to standard error when the program finishes.

.. code-block:: text

   Hello, world!

   Process finished with exit code: 0

Open ``hello/src/main.co`` to see the program Shuttle created.

.. code-block:: text

   using std::console;

   pub fn main() {
       std::println("Hello, world!");
   }

``using std::console;``
   This file imports the console component of the standard library.
   Its public functions are available through ``std::``. Put imports before
   declarations and end each one with a semicolon.

``pub fn main() {``
   ``fn`` declares a function, and ``pub`` makes it visible to other
   files. Cloth calls ``main`` when the program starts. The empty
   parentheses declare that it takes no parameters. The opening brace
   begins its body.

``std::println("Hello, world!");``
   Double quotes enclose a string literal. The parentheses pass that
   string to ``println``, which writes the text followed by a newline.
   The semicolon ends the call statement.

``}``
   The closing brace ends the function body. This ``main`` has no declared
   result, so reaching the closing brace finishes the program successfully.

Try adding ``std::println("Goodbye!");`` just below the first call, inside the
braces. Predict where the second message will appear, then run
``shuttle run hello`` to check. Remove the extra call before continuing.

2. Greet someone by name
------------------------

Read a name and use it in the greeting
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The console component also provides ``std::input``. Make two edits inside
the original ``main`` function.

``string name = std::input("What is your name? ") ?: "";``
   Insert this line above the greeting. A local variable declaration puts
   the type (``string``) before the name (``name``). The ``=`` initializes
   this variable with the value of the expression on its right.

   ``input`` displays the prompt and reads one line. Its result type is
   ``string?``, which can hold text or ``null``. In ``a ?: b``, Cloth keeps
   ``a`` when it has a value and uses ``b`` when ``a`` is ``null``.
   Pressing Enter on a blank line gives an empty string directly. If
   input ends before a line is read, the fallback supplies ``""``.

``std::println(#"Hello {name}!");``
   Replace the original ``println`` call. The ``#"`` opens an interpolated
   string. The braces enclose an expression, here the variable ``name``.
   Cloth inserts its value between the space and the exclamation mark.

Run the project from the same directory where you created it.

.. code-block:: sh

   shuttle run hello

Type ``Ada`` and press Enter.

.. code-block:: text

   What is your name? Ada
   Hello Ada!

   Process finished with exit code: 0

What will the greeting say if you press Enter without typing a name?
Run it again to check. The empty string contributes no characters, so
the greeting reads ``Hello !``.

Stop before greeting an empty name
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``pub fn<isize> main() {``
   Change the function header. Angle brackets after ``fn`` declare the
   result type. ``isize`` is a signed, pointer-sized integer. Each path
   that finishes ``main`` must now return an integer. Shuttle passes that
   result to the shell as the program's exit status.

``return -1 |name.isEmpty()|;``
   Insert this check immediately after reading ``name``. The dot selects
   the string's ``isEmpty`` method, and ``()`` calls it with no arguments.
   It returns ``true`` when the string contains zero characters.

   The pipes enclose a `guard <../language/statements/ControlFlow.rst#jump-guards>`_.
   Cloth checks the guard first. An empty reply makes ``main`` return
   ``-1`` immediately. With a name, execution continues at ``println``.

``return 0;``
   Add this statement after ``println`` and before the closing brace. A
   nonempty name reaches this line after the greeting is printed. Zero
   tells the caller that the program succeeded.

Compare your edits with the finished file.

.. code-block:: text

   using std::console;

   pub fn<isize> main() {
       string name = std::input("What is your name? ") ?: "";
       return -1 |name.isEmpty()|;

       std::println(#"Hello {name}!");

       return 0;
   }

Run ``shuttle run hello`` with ``Ada`` and then again with an empty line.
Before each run, predict which ``return`` will execute. You can inspect
the exit status immediately afterward with ``$LASTEXITCODE`` in PowerShell
or ``echo $?`` in a POSIX shell. Look for zero after the greeting and a
nonzero status after the empty reply.
