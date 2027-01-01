.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Imports and paths
=================

In ``using std::paths: FilePath = Path;``, the loader needs to find
``std::paths`` and the resolver needs to make ``Path`` available as
``FilePath``. The syntax tree preserves both names so a diagnostic can point
back to the spelling the programmer used.

Imports in the tree
-------------------

The parser records module paths for both header imports and
`fully qualified names <../../language/names/NameResolution.rst#fully-qualified-names>`_
on the source unit. Rewinding a speculative parse also discards its paths.
Before signature checking, the `import resolver
<../../../Compiler/Frontend/src/semantic/imports/resolution.co>`_ follows these paths
and binds each ``#`` selection under its complete spelling in the consuming
file. For example, ``std::console#input()`` is a ``CallExpression`` named
``std::console#input``. The usual call checker sees the public overloads.
A type such as ``std::random#Random`` resolves to the same declaration
as ``std::Random`` after a header import.

Nested generic arguments are stored in a type's spelling. During discovery
the resolver records the module name for each source. When substitution
needs a name for a declaration without an explicit selection, it rebuilds
the path from the module and enclosing scopes. This keeps ``std::FileError``
in a file read result tied to the original declaration across imports.

An ``ImportGroup`` has one ``ImportDeclaration`` and one ``ModulePath``
per file. For ``using std::{ console, fs = paths: FilePath = Path };``,
the second path's value is ``std::paths``. Its ``groupPrefix`` points to
``std`` and its token range ``[first, past)`` covers ``paths``. This
keeps diagnostics on the original tokens even when the prefix and file
are separated. Each path records whether the directive was public.

The parser attaches ``fs`` as an ``ImportAlias`` child of the declaration
and ``FilePath`` as an ``ImportAlias`` child of the ``Path`` selection.
The resolver `walks the namespace path
<../../../Compiler/Frontend/src/semantic/imports/connections.co>`_ to build
an `ImportScope <../../../Compiler/Frontend/src/semantic/imports/model.co>`_.
It records the source and destination scopes, where to look for forwarded
names and whether the import can see private declarations.
`selectName <../../../Compiler/Frontend/src/semantic/imports/bindings.co>`_ looks up
``Path`` and installs it as ``fs::FilePath`` in the consuming file.
Public selections forward the source spelling.
`TypeNames <../../../Compiler/Frontend/src/semantic/symbols/type_names.co>`_
records the file-qualified names of types reached through either alias.

Loading files
-------------

During `import discovery
<../../../Compiler/Frontend/src/semantic/imports/discovery.co>`_, the checker
follows imports from the entry file. One `ModuleLocator
<../../../Compiler/Frontend/src/semantic/imports/lookup.co>`_ caches directory
entries for the duration of discovery. It checks module mappings and searches
the source directory and the selected `standard library directory
<../../../Compiler/Frontend/src/semantic/imports/paths.co>`_.
The `source loader <../../../Compiler/Frontend/src/semantic/imports/sources.co>`_
reuses a source by canonical path and, when a native module supplies
generated imports, by owning module. This lets two libraries share a
source file and resolve its generated imports independently.

Binding selections
------------------

When a selection extends a namespace imported from another file,
`namespaceAt <../../../Compiler/Frontend/src/semantic/symbols/namespaces.co>`_
creates a local view and copies the public bindings into it. Further
selections extend that view. Other files still see the original namespace.
In the `namespace selection tests
<../../../Compiler/Tests/Frontend/Semantic/namespace-selections.test>`_,
``Helper.co`` imports ``sub``. Its caller selects only ``add`` from the
same namespace, so ``program::sub`` remains unavailable there.

After binding imports, the resolver opens namespaces using the members
already visible to the file. Each `import view
<../../../Compiler/Frontend/src/semantic/imports/views.co>`_ records the
source, destination and header separately from the bindings. On a failed
qualified lookup, these records let the checker identify an omitted
public name and label its selection without changing what the file can
access. See the `rendered diagnostic
<../../compiler/driver/Diagnostics.rst#a-name-missing-from-a-selection>`_.

Resolution order
~~~~~~~~~~~~~~~~

The resolver repeats public selections until no file gains another export. In
the `public import tests
<../../../Compiler/Tests/Frontend/Semantic/public-imports.test>`_, ``Left``
and ``Right`` import each other. Both paths to ``Item`` lead to the same
declaration.

Next the resolver binds local imports in order of namespace depth, opens
namespaces and resolves ``#`` names. Finally, the `prelude pass
<../../../Compiler/Frontend/src/semantic/imports/prelude.co>`_ adds names from
``std/prelude.co`` where the file has no binding for them. See the `prelude
lookup rules <../../language/names/Imports.rst#standard-library-prelude>`_.

The compiler resolves signatures across these scopes before checking bodies.
This lets a function call a later declaration and allows mutual recursion.
See `import resolution <../../../Compiler/Frontend/src/semantic/imports/resolution.co>`_.

Path identity
-------------

Each import pass uses one `CompilerPaths
<../../../Compiler/Frontend/src/file/compiler_path.co>`_ to resolve the
entry file once and reuse native storage across lookups. The entry keeps
its original spelling for diagnostics. A resolved name lives in a Cloth
string before the next lookup can overwrite the buffer. If resolution
or UTF-8 decoding fails, the caller keeps the requested spelling.
If a POSIX path exceeds the fixed buffer, the `buffer owner
<../../../Compiler/Support/include/cloth/native_buffer.h>`_ takes over
the allocation returned by ``realpath``.

Option parsing, entry loading, import resolution, output validation and
publication each own their path buffers. The driver releases the validation
buffers before lowering.

On Windows, the `path converter
<../../../Compiler/Support/include/cloth/windows_path.h>`_ uses one
``NativeBuffer`` for a terminated wide path. The `source reader
<../../../Compiler/Frontend/src/file/source_file.co>`_ copies each file
identity before converting another path. It uses the second buffer for
directory search state.

On every platform, a local ``DirectorySearch`` owns the search handle once
the directory opens. The reader decodes each borrowed name before calling
``next()`` again. The search destructor calls ``FindClose`` or ``closedir``
before the caller can reuse the buffer. The `file buffer test
<../../../Compiler/Tests/Frontend/Driver/compiler-contracts.co>`_ checks
that repeated scans release their handles and that names and source bytes
survive later scans and output writes.

`Frontend <index.rst>`__
