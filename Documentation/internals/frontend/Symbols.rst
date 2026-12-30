.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Symbols and scopes
==================

The driver creates one `SymbolTable
<../../../Compiler/Frontend/src/semantic/symbol_table.co>`_ for the entry
file and its imports. Each `source file
<../../../Compiler/Frontend/src/semantic/symbols/files.co>`_ has a
zero-based index and its own root scope. The `symbol arena
<../../../Compiler/Frontend/src/semantic/symbols/arena.co>`_ assigns
symbol and entry IDs starting at one. Zero marks a missing symbol or
the end of an entry chain.

Each symbol has a ``ScopeInfo`` record with the first and last entries,
the next field or enum case ordinal and the type guard's symbol ID.
`Declaration collection
<../../../Compiler/Frontend/src/semantic/symbols/collection.co>`_ assigns
ordinals independently in each scope. In the `enum payload fixture
<../../../Compiler/Tests/Frontend/Driver/enum-case-payloads.co>`_,
``Theme.Light`` is case zero even though two fields precede it.

Each `entry <../../../Compiler/Frontend/src/semantic/symbols/model.co>`_
binds a name to a symbol. `Scope lookup
<../../../Compiler/Frontend/src/semantic/symbols/lookup.co>`_ walks entries
in insertion order and checks whether each binding is local or exported.
Overloads share a name and retain their own signatures.

Looking up nested types
-----------------------

`TypePath <../../../Compiler/Frontend/src/semantic/types/names.co>`_
separates the enclosing scopes from the names to look up inside them.
In ``demo::api::Outer.Inner``, `symbol lookup
<../../../Compiler/Frontend/src/semantic/types/lookup.co>`_ resolves
``demo::api`` first, then finds ``Outer`` and its nested type ``Inner``.
In ``demo::api::lib.Types#Outer.Inner``, the first lookup uses the
entire file-qualified name ``demo::api::lib.Types#Outer``. Both paths
retain ``Outer.Inner`` as the short name for diagnostics.

Generic argument lists store type names as text. The
`type resolver <../../../Compiler/Frontend/src/semantic/types.co>`_ and
`generic substitution <../../../Compiler/Frontend/src/semantic/generics/substitution.co>`_
use the same qualified spelling for a selected type. This preserves its
identity when a caller and a callee use different spellings. The
`qualified name tests <../../../Compiler/Tests/Frontend/Semantic/qualified-names.test>`_
cover both matching arguments and distinct types with the same short name.

`Frontend <index.rst>`__
