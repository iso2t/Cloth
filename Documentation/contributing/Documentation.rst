.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Writing Cloth documentation
===========================

Write project documentation in reStructuredText (``.rst``) and use
``README.rst`` for READMEs.

Choose a page by the question a reader wants to answer. When a change
affects what a programmer can write or how someone uses the compiler,
update the relevant guide in the same pull request. Group related chapters
in subject directories and link them from the manual's index. Keep project
plans and progress notes outside the repository.

Choose a page
-------------

* **Write a Cloth program.** A first-program walkthrough shows the source,
  how to run it, and the expected result. Explain language rules in the
  language reference, as in `Calls and results <../language/expressions/Calls.rst>`_.
* **Use the compiler.** Describe each option's spelling, arguments, defaults,
  and valid combinations in the `compiler flags reference <../compiler/Flags.rst>`_.
  Put commands, supported native features, and link dependencies for
  ``--emit-object`` in the `object-file guide <../compiler/driver/Objects.rst>`_.
* **Maintain the compiler.** Describe the facts a pass produces or consumes,
  the implementation that owns them, and the tests that exercise the contract
  in the `compiler internals chapters <../compiler/index.rst#for-compiler-contributors>`_.
  The `compiler overview <../../Compiler/README.rst>`_ links to those chapters.
* **Contribute to Cloth.** Put workflows such as testing and submitting
  changes with the `contributor guides <../Welcome.rst#contributing>`_.

For a range step, a programmer needs to know when the assignment runs
and which counter value the body sees next. A maintainer needs to know
which LLVM block supplies that value on the back edge. See `Explicit
steps <../language/statements/ControlFlow.rst#explicit-steps>`_ and
`Backend control flow <../compiler/internals/Backend.rst#control-flow-and-effects>`_.

Review the layout
-----------------

Pick a reader's question, such as how Cloth chooses an overload. Try to
reach the answer by following links from the `repository README
<../../README.rst>`_ or the `welcome page <../Welcome.rst>`_.

If the answer is hard to find, add a link whose text names the topic.
Keep the full explanation on one page so future changes have one place
to update. When moving a page or renaming a heading, update links to
its old path or section.

Link a manual from source
-------------------------

When a source file owns a documented rule, put the repository-relative
path to its ``.rst`` page near the top of that file. Keep the SPDX line
first, leave a blank line, and put the pointer before the includes. Use
forward slashes and match the filename's case.

.. code-block:: cpp

   // SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

   // See Documentation/compiler/Flags.rst

Choose the implementation or public header where a contributor would
change the rule. A chapter can cover several files. Add its pointer when
the page exists and update it in the same change if the page moves.
Link back to the source from the manual when it helps explain a contract.

Check an example
----------------

Check the behavior in the implementation and choose a test that exercises
the claim. A frontend check can show that the compiler accepts a program.
For a claim about output, use a test that runs the program.

Link to the tested source so readers can run the same example. The
``println`` test checks that the program prints ``Hello, world!`` on its own
line and exits successfully. See the
`example program <../../Compiler/Tests/Frontend/Driver/Inputs/println.co>`_ and
its `driver test <../../Compiler/Tests/Frontend/Driver/println.test>`_.

Run this case from the repository root. On Windows with MinGW, use
``mingw32-make`` in place of ``make``.

.. code-block:: console

   make test-file CASE=Compiler/Tests/Frontend/Driver/println.test
