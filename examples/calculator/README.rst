.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Calculator
==========

Run the calculator from the repository root. Quote ``*`` to keep the
shell from expanding it to a list of filenames.

.. code-block:: sh

   shuttle run examples/calculator -- 6 '*' 7

This prints ``42``. The `console program <Console/src/main.co>`_ checks
the argument count before indexing ``args``. A second guarded return
rejects invalid integers, so both operands are available to the match.

.. code-block:: text

   int<64>? result := args[1]... {
       when "+" = add(left, right);
       when "-" = subtract(left, right);
       when "*" = multiply(left, right);
       when "/" = divide(left, right);
       when _ = return fail(2, USAGE);
   };
   return fail(1, "Cannot divide by zero.") |result == null|;

An unknown operator takes the ``when _`` arm and exits ``main`` with
status 2. For division by zero, `divide <Arithmetic/src/api.co>`_ returns
``null``. The guard after the match catches that result and exits with
status 1. A successful calculation prints the result and exits with status 0.

See `building both targets <../../Documentation/shuttle/Targets.rst>`__
for the manifest and the separately compiled arithmetic library.
