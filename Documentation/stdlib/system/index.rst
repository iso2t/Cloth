.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ending the process
==================

Import ``std::system`` to use ``std::exit``. Add ``using namespace std;``
to call it as ``exit``. The one-argument form evaluates its integer code once, converts it to a
signed 32-bit ``int`` on either target width, and flushes buffered output.
Calling it inside a helper ends the whole process. Windows exposes the
32-bit exit status. Unix exposes its low eight bits.

Neither overload unwinds active scopes. User destructors for live
instances are skipped, including when the exit code is zero. To run
`normal scope cleanup <../../language/ownership/Destruction.rst#scope-exit-and-process-termination>`_,
return a status from ``main``.

When the converted status is nonzero, the program writes diagnostic
``C5000`` to standard error. It shows the requested status and highlights
the ``exit`` token in the source line that ran. Status zero skips the
diagnostic. Returning an integer from ``main`` also skips it.

This program prints ``1`` to standard output, highlights the exit call on
standard error, and exits with status 7.

.. code-block:: text

   using std::console;
   using std::system;

   pub fn<int> main() {
       std::println(1);
       std::exit(7);
   }

Printing a reason
-----------------

In ``std::exit(code, reason)`` the reason is a ``string?``. The call writes
the message's UTF-8 bytes to standard output and exits. Include a newline in
the string if you want one. An embedded null byte counts as output. An empty
string or ``null`` writes zero bytes.

Cloth evaluates both arguments once, in order. If either returns from the
enclosing function or calls ``std::exit`` itself, that happens immediately.
If writing or flushing fails, the runtime reports the error on standard
error and exits with status 1.

`Standard library <../index.rst>`__
