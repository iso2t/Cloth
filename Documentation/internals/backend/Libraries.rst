.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Separate compilation
====================

The `export selection pass <../../../Compiler/Backend/src/native/exports.co>`_
reads the library entry units from the checked program. A named library seeds
the lowering queue with its concrete public functions at file or namespace
scope and their default argument thunks. Functions enter the queue in
qualified name order. Overloads keep their declaration order.

Private helpers and ordinary source imports enter the queue when reached. A
call to another native library creates an external LLVM declaration. Generic
instances continue to use the requesting object's specialization cache.

The consumer also lowers methods and destructors of imported classes. Only
the provider compiles their C and assembly preambles.

When a concrete member of a public type directly calls a private native binding in
the library entry file, the provider defines a hidden ``cloth_private_v1``
symbol. Both objects record its signature so Shuttle can check the link. Cloth
callers cannot import the binding. The `NativeBuffer test
<../../../Compiler/Tests/Frontend/Driver/native-buffer.co>`_ links a separate
consumer and checks that all three raw imports fail.

Exported symbols
----------------

The `symbol encoder <../../../Compiler/Backend/src/native/symbols.co>`_
builds the ``cloth_v1`` link name from the module, namespaces, function name
and checked signature. The `shared encoding routines
<../../../Compiler/Backend/src/native/encoding.co>`_ write normalized
identifiers as UTF-8 hex components. Parameter and result types record the
checked base name, integer or floating width and nullability.

A `struct result <../../../Compiler/Backend/src/native/structs.co>`_ also
records the concrete type arguments, target size and alignment, and each
field's normalized name, type and byte offset in declaration order. Shuttle
can detect a field swap even when the total size and alignment stay the
same.

A default thunk adds its parameter index to the link name. The same
overload stays addressable after source relocation, declaration
reordering or a parameter rename. The `native module pass
<../../../Compiler/Backend/src/native_module.co>`_ adds parameter names,
optional markers and default pointer sources to the link name for the
interface record. It sorts these entries together with the `constant
signatures <../../../Compiler/Backend/src/native/constants.co>`_ in each
module, then sorts the module records. String constants keep their
original UTF-8 bytes.

Changes to the checked signature or calling convention require rebuilding
consumers. ABI changes to encoding or value representation require a
new version of the link name. The `separate-compilation regression
<../../../Compiler/Tests/Frontend/Driver/native-library.test>`_ checks symbol
bindings and relinks an existing consumer object with a changed provider.

`Backend <index.rst>`__
