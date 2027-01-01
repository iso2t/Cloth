.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Source files, tokens and trees
==============================

A diagnostic printed during code generation still needs the original source
text. ``SourceFile`` owns the UTF-8 bytes and path. A ``TokenSpan`` borrows
that file, so its owner must keep it alive until diagnostics and code
generation finish.

The `source reader <../../../Compiler/Frontend/src/file/source_file.co>`_
returns ``std::Result<SourceFile, SourceError>``. It checks the file name
and extension before opening a regular file. Once open, it saves the
outcome of ``readResult()`` and closes the file even if the read failed.
A read error takes precedence over a close error. Either failure stops
``std::try`` from passing bytes to the UTF-8 decoder.

The driver and import loader match the result. On failure they report
the path and, for invalid UTF-8, the one-based byte offset. On success
the driver owns the entry file and its ``SourceUnit``. For an imported
file, the loader moves both objects into ``SymbolTable.imports`` after
collecting declarations.

The token stream
----------------

The `parser <../../../Compiler/Frontend/src/parser/parser.co>`_ treats
``.co`` and ``.clib`` files alike. The lexer owns the raw token array. The
`source unit <../../../Compiler/Frontend/src/ast/source_unit.co>`_
constructor reads the tokens one at a time and keeps its own sequence
without newlines. The lexer and its array go out of scope before parsing
starts. The ``-L`` printer reads the lexer directly, so its output still
includes the newlines.

Use normalized names for identifier comparisons and the original spelling for
`diagnostic labels <../diagnostics/index.rst>`_. The `symbol table reporting
helpers <../../../Compiler/Frontend/src/semantic/symbols/diagnostics.co>`_
pass the original byte offsets to the renderer.

The `source unit <../../../Compiler/Frontend/src/ast/source_unit.co>`_ owns the tokens and
nodes. Starting at ``root()``, use ``node(id)`` to read a node and
``child(id, index)`` to visit its children in source order. The
`tree printer <../../../Compiler/Frontend/src/util/ast_printer.co>`_ uses this same interface.

Embedded source
---------------

The `interop header scanner <../../../Compiler/Frontend/src/lexer/interop_block.co>`_
recognizes the language, selectors and an optional balanced operand
list. The `language registry <../../../Compiler/Frontend/src/interoperability/language.co>`_
selects a scanner. Each ``InteropBlock`` token keeps the original braces,
contents and byte span. The `interop parser
<../../../Compiler/Frontend/src/parser/subs/interop_parser.co>`_ recognizes
``<->`` only in a register list. It leaves other operators unchanged.

``SourceUnit.interopSites`` indexes preambles, function bodies and inline
statements in source order. Roll it back with the node arena on a failed
parse. The `binding checker <../../../Compiler/Frontend/src/interoperability/binding.co>`_
records native signatures in ``CheckedProgram.interopBindings``.
`Assembly checking <../../../Compiler/Frontend/src/interoperability/assembly.co>`_
validates selectors even for unused declarations. The `backend
<../backend/Module.rst>`__ also visits uncalled bodies to check their source.

Normalized identifiers
----------------------

The driver owns one `identifier normalizer
<../../../Compiler/Frontend/src/util/unicode_identifier.co>`_ for the
entry file, its imports and native link names. Exact matches and pairs of
ASCII names skip normalization. For other comparisons, the normalizer
uses two `native buffers <../../../Compiler/Support/src/api.co>`_ so it can
compare both spellings in Unicode normalization form C (NFC). Each
buffer holds decomposed UTF-32 scalars, then the UTF-8 result in the
same storage. Leave space for the trailing zero and compare only the
bytes written.

Directory entries and link names keep their own strings. The
`saved identifier test <../../../Compiler/Tests/Frontend/Driver/compiler-contracts.co>`_
checks that a saved key survives reuse and cleanup. The
`module name test <../../../Compiler/Tests/Frontend/Driver/unicode-module-name.co>`_
links separately compiled files that spell the same name differently.

Inspect a source unit
---------------------

To inspect `a declaration and its updates
<../../../Compiler/Tests/Frontend/Driver/grouped-bindings.co>`_, run these
commands from the repository root. The internal driver modes ``-P`` and
``-S`` stop after parsing and symbol collection respectively.

.. code-block:: sh

   cloth -L --src Compiler/Tests/Frontend/Driver/grouped-bindings.co
   cloth -P --src Compiler/Tests/Frontend/Driver/grouped-bindings.co
   cloth -S --src Compiler/Tests/Frontend/Driver/grouped-bindings.co

The `token table <../../compiler/Flags.rst#lexer-modes>`_ shows one token for
``?:=``. In the tree, the ``BindingTarget`` for ``bonus`` carries a
``?`` modifier. The next target, ``enabled``, starts a ``def`` group.
The symbols include both results of ``velocity``. Run the compiler
without an inspection flag to check local types and writable storage.

`Frontend <index.rst>`__
