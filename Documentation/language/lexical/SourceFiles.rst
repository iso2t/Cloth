.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Source files
============

Put imports at the top of a source file, before any declarations. You can
declare functions, types and `compile-time constants
<../bindings/Constants.rst>`_ at file scope or inside `namespace blocks
<../names/Namespaces.rst#namespace-blocks>`_. A single function is a
complete source file.

.. code-block:: text

   fn<string> label(int count) = #"count = {count}";

Save the file with a ``.co`` or ``.clib`` extension. You can compile ``label``
on its own as a library. To run it as a program, add an `entry point
<../../compiler/Flags.rst#program-kind>`_.

Statement boundaries
--------------------

End each binding, assignment, update, expression statement, or jump with
a semicolon, including the last one before ``}``. Imports and declarations
with an ``=`` body also take a semicolon. A braced pipeline used as a
statement ends with ``};``, as in ``value { |> print(_) };``.

Braced functions, types, ``if``, ``while`` and ``for`` statements and
standalone `matches <../control-flow/Match.rst>`_
end at their closing brace. Each ``when`` arm inside a match ends with
a semicolon, including an arm with a block body.
For example, ``fn stop() { return; }`` and ``fn stop() = return;`` both
define a function that returns immediately.

Whitespace
----------

LF, CRLF, and a lone CR each count as one newline.
Wherever the grammar accepts a space, it also accepts a newline. An import
can wrap before its colon, and an expression can continue onto the next
line. In a generic call such as ``first<int>(x)``, keep the name next to
``<`` and the closing ``>`` next to ``(``.

Source text uses UTF-8. See `Identifiers <Identifiers.rst>`_ for
the spelling and comparison of names.

`Lexical <index.rst>`__
