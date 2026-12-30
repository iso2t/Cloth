.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth Standard Library
======================

The `standard library manual <../../Documentation/stdlib/index.rst>`__ lists
the imports, functions and types in each component. To work on the library
itself, start in `StandardLibrary/src/ <StandardLibrary/src/>`__. The
project manifest `build.k <build.k>`__ declares the `StandardLibrary module
<StandardLibrary/module.k>`__.

* `Files <../../Documentation/stdlib/files/index.rst>`__
* `Collections <../../Documentation/stdlib/collections/index.rst>`__
* `Numeric methods <../../Documentation/stdlib/numeric/index.rst>`__

Use library sources
-------------------

Pass ``--stdlib Compiler/Stdlib/StandardLibrary/src`` from the repository root
to `check a local edit
<../../Documentation/contributing/StandardLibrary.rst>`__ before updating the
bundled copy.

Check a single module
---------------------

Use a `one-line consumer <../../Documentation/contributing/StandardLibrary.rst#check-a-single-module>`__
to check a component in isolation.

Validate the library sources
----------------------------

`Check the imports and run the native consumers
<../../Documentation/contributing/StandardLibrary.rst#validate-the-library-sources>`__.

Pointers and references in library code
---------------------------------------

Review the `rules for borrowing storage
<../../Documentation/contributing/StandardLibrary.rst#pointers-and-references-in-library-code>`__
before adding a library operation.

Strings, characters, and booleans
---------------------------------

The library supplies `methods on text, characters and booleans
<../../Documentation/stdlib/primitive/index.rst>`__ without an import.

Numbers and math
----------------

See `numeric methods <../../Documentation/stdlib/numeric/index.rst>`__
and `math functions <../../Documentation/stdlib/math/index.rst>`__.

Parsing signed decimal integers
-------------------------------

`Parse a string <../../Documentation/stdlib/strings/index.rst>`__ into a signed integer
and handle a missing or out-of-range value.

Random numbers
--------------

`Seed a generator <../../Documentation/stdlib/random/index.rst>`__ to repeat a sequence of draws.

Choosing bounds
---------------

Choose `open or closed ranges <../../Documentation/stdlib/random/index.rst#choosing-bounds>`__
and handle empty intervals.

Other draws
-----------

`Draw a boolean or fill an array of bytes <../../Documentation/stdlib/random/index.rst#other-draws>`__.

MD5 checksums
-------------

`Compute a checksum <../../Documentation/stdlib/hash/index.rst>`__ from a string or a byte array.

Paths, files, and text
----------------------

`Build a path <../../Documentation/stdlib/paths/index.rst>`__ and use it to `read or write a file
<../../Documentation/stdlib/files/index.rst>`__.
