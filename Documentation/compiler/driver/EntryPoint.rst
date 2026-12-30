.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

The executable entry point
==========================

Compile the entry file with ``--kind executable``. It must declare
one top-level ``main``. Other files can provide helpers.

A native ``main`` can take no parameters or receive the command-line arguments
as ``string[]`` or ``string[]?``. The first element is the first argument
after the executable name. This program returns the number of arguments.

.. code-block:: text

   pub fn<isize> main(string[] args) = args::size -> isize;

With no arguments, this program returns zero because ``args`` is empty. If the
parameter had type ``string[]?``, it would receive ``null`` instead. Passing
one empty string gives either form an array of length one.

Arguments are UTF-8 strings. Windows converts the wide command line into
owned strings. On Linux the runtime validates and borrows the process
argument bytes. A retained string stays readable after the runtime releases
the argument array. Invalid input causes a runtime error before ``main``
starts.

Link programs that take arguments with `the target runtime <Linking.rst>`__.
On MinGW add ``-lshell32``.

Exit status
-----------

A ``void`` entry returns status zero. An ``isize`` or signed ``int``
result becomes a signed 32-bit native status. Narrow values are sign
extended and wider values contribute their low 32 bits. Windows reports
all 32 bits. A Linux parent observes the low eight bits.

Returning from ``main`` runs scope cleanup. Calling
`std::exit <../../stdlib/system/index.rst>`__ ends the process immediately.
A nonzero ``std::exit`` status also produces a diagnostic.

`Driver <index.rst>`__
