.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Strings, interpolation and formatting
=====================================

A string value holds a data pointer, a target-sized UTF-8 byte length,
and a storage owner. A literal's bytes live in a private constant global
and its owner is null. For a string ``::size`` query, lowering
counts UTF-8 leading bytes up to the stored length, so an embedded zero
counts as a character. See `string lowering
<../../../Compiler/Backend/src/lowering/text/string_value.co>`_ and its `linked tests
<../../../Compiler/Tests/Frontend/Driver/string-size.test>`_.

The `text runtime <../../../Compiler/Runtime/src/text.c>`_ measures joins
and UTF-8 encodings before writing into the result's storage.
The encoder reserves three extra bytes because
``utf8proc_encode_char`` needs four writable bytes even for a final ASCII
character. Only the encoded bytes count toward the string length.

Building a string
-----------------

The `standard library's string methods
<../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_ map case
and choose non-overlapping matches in Cloth. A private writer runs the
same loop twice for a changed result. The first pass counts UTF-8 bytes.
The second encodes scalars and copies replacement strings directly into
one allocation. Case conversion copies an unchanged prefix as a single
slice and reuses the input if no scalar changes. ``replaceFirst`` joins
two slices and the replacement through string interpolation.

The `writer intrinsics
<../../../Compiler/Backend/src/lowering/text/intrinsics.co>`_ carry the
reservation in a string with an owner and no readable bytes. The runtime
checks each append against the owner's next byte offset and capacity.
Finishing requires a full reservation and seals it against further writes
through any copy. The returned string retains that same owner. The
`transformation test <../../../Compiler/Tests/Frontend/Driver/string-transformations.co>`_
counts both string and array allocations in compiled Cloth code.

``split`` counts non-overlapping matches, reserves the result array and
retains views into the original string. A character separator needs at
most four bytes on the stack. ``encodeUtf8`` copies the stored bytes once
into an independent mutable array.

Formatting and interpolation
----------------------------

For a checked ``FormatCall``, `format lowering
<../../../Compiler/Backend/src/lowering/text/format.co>`_ evaluates the
arguments in source order and validates the pattern before rendering. A
private byte array holds the growing result, including room for the string
owner. The `pattern writer
<../../../Compiler/Backend/src/lowering/text/writer.co>`_ copies literals,
collapses ``%%`` and writes numeric fields into that storage.

Text width and precision count Unicode scalars. A custom ``::str`` runs once
per field. Its result stays live through the append. Finishing transfers the
allocation to the returned string and clears the array so its cleanup cannot
free the result.

The `interpolation pass
<../../../Compiler/Backend/src/lowering/text/interpolation.co>`_ evaluates
each part in source order and retains its text until the join. It can
borrow a struct receiver for ``::str``. Console arguments are evaluated
as values. A null value contributes an empty string to console output
and ``"null"`` to an interpolated string.

Array interpolation uses the same output buffer operations as
``std::format``. Built-in numeric and character formatters can read the
original array. A custom formatter can modify later elements through an
alias, so lowering takes a snapshot first.

The `compiled output checks
<../../../Compiler/Tests/Frontend/Driver/runtime-output.co>`_ count
allocations for formatting, printing, splitting and encoding. The ordinary
variadic library implementation still uses retained pattern slices and a final
join. The `construction test
<../../../Compiler/Tests/Frontend/Driver/text-construction.test>`_ releases
the pattern before reading those slices.

Reading and retaining text
--------------------------

Console input grows the string's storage while the reader has exclusive
access. It validates the bytes before returning a string and releases
them on failure. Once a string can have views, its storage stays at a
fixed address. The `string lifetime test
<../../../Compiler/Tests/Frontend/Driver/string-lifetime.co>`_ keeps a
slice of a resized line across 4,095 subsequent reads.

A copy or nonempty substring retains the reference-counted owner of the
UTF-8 bytes. Replacing a stored string or leaving its scope releases one
reference. The last release frees the allocation.

A call borrows string arguments and transfers ownership of each string
result to the caller. Arrays and aggregate fields use the same copy and
disposal operations.

Walking a string by character
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

During a native Cloth call, ``charAt`` remembers the next scalar index and
byte offset for the most recently indexed string view on each thread. This
cursor retains the view's owner. Reading consecutive indices in the same
view decodes each scalar once.

The ``substring`` method can resume at that offset to locate its start, then
scan to its end. A backward lookup or a different view starts at byte zero.
The outermost Cloth call clears the cursor on return, so a native caller can
reuse borrowed storage. See the `linked traversal test
<../../../Compiler/Tests/Frontend/Driver/char-at-traversal.co>`_.

Trimming finds the scalar bounds of a view. Case conversion and replacement
use the same cursor to read the input sequentially on each pass.
See `Building a string <Text.rst#building-a-string>`__ for the two passes over the input.

`Backend <index.rst>`__
