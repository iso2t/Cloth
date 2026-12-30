.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Writing Cloth documentation
===========================

Start with a question someone will bring to the manual. “When does a
default argument run?” belongs in the language reference. “How does the
backend pass that argument to a library?” belongs in compiler internals.
Give each rule one home and link to it from related topics.

Choose a manual
---------------

* **Guide.** Teach a skill through a working program. Introduce each
  construct before using it and show what the reader should see.
* **Language reference.** Specify what a program means, including which
  programs Cloth rejects and what happens at run time.
* **Standard library.** Give the import, public signature, results,
  mutations, ownership, failure cases and an example of each operation.
* **Compiler.** Explain command-line options, target support, object files,
  linking and diagnostics.
* **Shuttle.** Show how to configure a project, declare dependencies,
  select a target and run it.
* **Internals.** Explain the contracts between compiler stages and the
  runtime. Identify the implementation and tests for each contract.
* **Contributing.** Describe development, testing, review and release work.

Choose a page
-------------

Write project documentation in reStructuredText. Use a lowercase subject
directory, with hyphens between words, and a short ``index.rst`` that
introduces the subject and links to its topics. Use PascalCase for new
topic filenames. Keep the SPDX comment first. Use ``README.rst`` for a
component overview and link to the relevant manuals for details.

Give each page a question a reader can answer without reading the whole
chapter. Positional and named arguments belong together. Overload resolution
deserves its own page. Open a page directly from a search result and check
that you can find the definition, the answer and a link back to the subject
index.

Write a language rule
---------------------

State the ordinary case first. Give the spelling and a small example.
Explain its result before introducing exceptions. Describe evaluation
order, side effects, storage lifetime or failure behavior wherever these
change the outcome. Use “must” for requirements and “may” for permitted
alternatives. Write in the present tense.

Use the terms a reader needs to distinguish. A *parameter* belongs to a
declaration. An *argument* belongs to a call. That distinction matters when
the reader wants to know what happens to a missing value.

    For a parameter declared as ``int? amount ?: 1``, omitting the
    argument supplies ``1``. Passing ``null`` supplies ``null``.

Explain how to declare a default in the `parameter reference
<../language/functions/Parameters.rst>`__ and when it runs in the `argument
reference <../language/functions/Arguments.rst>`__. Link both meanings of
``?:`` from the `symbol index <../language/Symbols.rst>`__. Use the
`glossary <../language/Glossary.rst>`__ for terms shared across chapters.

Use the names from the example in your explanation. If two variables refer
to the same counter, show which write changes the value that the other name
reads. A sentence that gives only the program's exit status leaves the
reader to work out why.

Keep implementation history, test procedures and compiler data structures
out of the language rules. Describe a target restriction in the compiler
manual and link to it from the affected feature. If a test and the manual
disagree, reduce the case and check the intended behavior before revising
the rule. Keep plans and audit notes outside the published manuals.

Link a manual from source
-------------------------

Put the repository-relative path near the top of the file that implements
the rule. Keep the SPDX line first, leave a blank line, then place each
pointer before the imports. Match case and use forward slashes.

.. code-block:: text

   // SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

   // See Documentation/language/functions/Overloading.rst

Several implementations can share a page. A file that owns independent
rules may point to several pages. Link to an internals chapter for an
implementation contract. For a library component, include its index
and each of its API pages. Update the pointers in the same change as
the documented behavior.

Check an example
----------------

Read the test's ``RUN`` lines to find out what it verifies. A frontend check
can tell you whether Cloth accepts a declaration. To verify output, compile,
link and run the published code. Supply the missing
context for a fragment. For a failure example, check the diagnostic or exit
status and show how to correct it.

For example, the `driver test
<../../Compiler/Tests/Frontend/Driver/println.test>`_ runs the `greeting
program <../../Compiler/Tests/Frontend/Driver/Inputs/println.co>`_ and checks
its output and exit status. Run it from the repository root.

.. code-block:: console

   make test-file CASE=Compiler/Tests/Frontend/Driver/println.test

See `Running Cloth tests <Testing.rst>`_ for prerequisites.

Check the manuals
-----------------

From the repository root, install Docutils in your Python environment
and check the local links, section names, indexes and source pointers.
The check also flags pages that contain only headings and links. Give
each index a short introduction that explains what its topics cover.

.. code-block:: sh

   python3 -m pip install -r scripts/docs/requirements.txt
   make docs-check

Use ``make docs-check PYTHON=path/to/python`` to choose a different
interpreter. The check includes new files that Git sees in the checkout
and skips ignored files.

Run ``make docs-examples`` to repeat those checks and test the examples.
This target builds Cloth and Shuttle as needed. It runs in CI on Ubuntu
x86-64 and needs the `build toolchain <Building.rst#toolchain>`__, a POSIX
shell, ``ar`` and the Clang libraries used to generate C bindings.

The target also compares the keyword and operator indexes with the token
declarations, checks the options in both tools' help and looks for each
public standard library name in the component manual. Review each overload's
signature and behavior separately.

Add the expected result beside the other examples for that subject in
``scripts/docs/``. Check a value, output, exit status or diagnostic. For a
fragment, supply any surrounding declarations in the test.

The tests read code blocks in page order. If you move an example, keep the
test's unpacking order in sync. For instance,
``suite.page("language/functions/Parameters")`` in `examples.py
<../../scripts/docs/examples.py>`__ reads the page's ``text`` blocks. The
`guide tests <../../scripts/docs/projects.py>`__ also run the chapters in
sequence in a new Shuttle project.

Review the layout
-----------------

Follow a reader's question from the `repository README <../../README.rst>`_
through the relevant index. Try a lookup by keyword or symbol as well. Check
the rendered headings, examples and links.

Read the examples in order, starting with an empty project. Is every file
named before the reader needs it? Can you tell where to run each command and
whether a number on the page is printed output or an exit status? If a
chapter changes one line of a program, try that edit and check that the
result matches the explanation.

When moving a page, update its parent index and link directly to the new
location from manuals, READMEs, source comments, scripts and contributor
tools. Delete the old file. A page of forwarding links clutters search
results and the chapter list. Update the website navigation and put any
URL redirects in the website repository.

`Contributing to Cloth <index.rst>`__
