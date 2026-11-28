.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth Standard Library
======================

The standard library's `build.k <build.k>`_ declares the
`StandardLibrary module <StandardLibrary/module.k>`_. Its source root is
``StandardLibrary/src/``. Import public names from their defining module.
For example, ``using Collections : List;`` selects ``List`` from
`Collections.co <StandardLibrary/src/Collections.co>`_.

``List<T>`` stores independent values and supports iteration through
``Snapshot<T>``. The same module supplies ``OwningList<T>``, which takes
deletion authority over class objects and provides checked reads,
snapshot iteration, and ordered cleanup. It also exports ``Deque``,
``Queue``, and ``Stack``. See the `collection iteration guide
<../Documentation/language/statements/ControlFlow.rst#collection-iteration>`_
and the `ownership rules <../Documentation/language/objects/Ownership.rst#owning-lists>`_.

Import the console functions a source file uses, for example
``using Console : println;``. The standard library defines ``print``,
``println``, and ``input`` in `Console.co <StandardLibrary/src/Console.co>`_.

Validate the library sources
----------------------------

Run these commands from ``Stdlib/`` in the checkout. Use ``mingw32-make``
in place of ``make`` on Windows with MinGW.

.. code-block:: sh

   make -C .. run
   make -C .. test-file CASE=Tests/Compiler/Semantic/stdlib-modules.test
   make -C .. test-file CASE=Tests/Compiler/Driver/stdlib-native.test

The first command checks the `library entry <StandardLibrary/src/Library.co>`_
and its collection imports. The second checks the entry and imports every
other shipped module from a separate consumer at both 32 and 64 bits. The
third links and runs consumers of the collection, math, text, path, and
file modules. See the `full-library fixture
<../Tests/Compiler/Semantic/stdlib-modules.test>`_ and the
`test prerequisites <../Documentation/contributing/Testing.rst#test-dependencies>`_.

To run the collection example from the repository root, compile the consumer
and link its object with the runtime archive for the target.

.. code-block:: sh

   build/cloth --kind executable --src Tests/Compiler/Driver/Inputs/stdlib-collections.co --emit-object build/collections.o
   cc build/collections.o "build/lib/cloth/$(build/cloth --print-target)/libcloth_runtime.a" -o build/collections

Running ``build/collections`` prints ``40`` and ``2`` on separate lines as the
owned children are destroyed, then exits with status 42. On Windows use
``build/cloth.exe``, MinGW ``gcc``, and ``build/collections.exe``, adding
``-lshell32`` to the link command. For the text and file link inputs,
see the `runtime dependencies <../Documentation/compiler/driver/Objects.rst#runtime-dependencies>`_.

Check a single module
~~~~~~~~~~~~~~~~~~~~~

To check edits to ``Strings``, save this one-line consumer as
``build/check.co`` in the repository checkout.

.. code-block:: text

   using Strings : *;

From the repository root, run the checks against the working copy of the
standard library. On Windows use ``build/cloth.exe``.

.. code-block:: sh

   build/cloth --kind library --stdlib Stdlib/StandardLibrary/src --target-bits 32 --src build/check.co
   build/cloth --kind library --stdlib Stdlib/StandardLibrary/src --target-bits 64 --src build/check.co

A successful check prints nothing and exits with status 0. Passing
``Strings.co`` directly to ``--src`` reports ``C3136`` because the decoder's
``text.utf8.decode`` intrinsic requires an import from the selected standard
library. To check the file or collection APIs, change the import in
``check.co`` to ``using Files : *;`` or ``using Collections : *;``.

Strings, characters, and booleans
---------------------------------

``String``, ``Char``, and ``Bool`` supply methods on the primitive types
``string``, ``char``, and ``bool``. With the standard library selected, a call
such as ``text.trim()`` needs no import. String indices count Unicode scalar
values, and ``split`` accepts either a character or a string separator.
See the `primitive declarations <StandardLibrary/src/cloth/lang/Primitive.co>`_
and the `method reference <../Documentation/language/expressions/Builtins.rst#character-and-string-methods>`_.

Numbers and math
----------------

The standard library prelude makes ``Number`` available in every source file.
Use it in a bound such as ``fn<T> twice<T: Number>(T value) = value + value;``.
Signed and unsigned integers, target-sized integers, and floating-point
types satisfy this interface. A numeric type parameter retains its caller's
exact type. Classes can implement ``Number`` explicitly and provide the
operators their callers use. See the `prelude <StandardLibrary/src/cloth/lang/Prelude.co>`_.

The library declares ``abs``, ``clamp``, ``signum``, and ``::str`` on both
``Integer`` and ``Float``. Integers also provide ``smaller``, ``leadingZeros``,
``trailingZeros``, and ``toStringRadix``. Within each family, ``Self`` preserves
the receiver's exact type. See the `Cloth declarations
<StandardLibrary/src/cloth/lang/num/Number.co>`_ and the `numeric method reference
<../Documentation/language/expressions/Builtins.rst#standard-library-integer-methods>`_.

``Math`` exports ``E()``, ``PI()``, and ``TAU()`` as 64-bit floating-point values.
The ``magic<T>(T value)`` function in ``cloth.lang.num.NumberUtilities`` returns
its argument with the same type. See the `math functions <StandardLibrary/src/Math.co>`_
and the `numeric utility <StandardLibrary/src/cloth/lang/num/NumberUtilities.co>`_.

Paths, files, and text
----------------------

``pathOf(string spelling)`` constructs a ``Path`` whose public ``spelling``
field holds the supplied string. ``File::new`` accepts a ``Path`` or a
``string``. Import the path, file, and UTF-8 functions from their modules.

.. code-block:: text

   using Paths : Path, pathOf;
   using Files : File, FileError;
   using Strings : encodeUtf8, decodeUtf8;

   fn<Path> manifest() = pathOf("module.k");
   fn<File> reader(Path path) = File::new(path);
   fn<FileError?> openFile(File file) = file.open();
   fn<unsigned int<8>[]?, FileError?> chunk(File file, usize limit) = file.read(limit);
   fn<unsigned int<8>[]> asBytes(string text) = encodeUtf8(text);
   fn<string?> asText(unsigned int<8>[] bytes) = decodeUtf8(bytes);

``file.open()`` returns a nullable ``FileError``. ``file.read(maxBytes)``
returns two ordered results, a nullable byte array and a nullable error.
The declared cases are ``InvalidPath``, ``NotFound``, ``PermissionDenied``,
``OpenFailed``, ``AlreadyOpen``, ``NotOpen``, and ``ReadFailed``. A successful
read at end of file returns a present empty byte array and a null error.
Deleting the file closes the native stream. UTF-8 decoding returns an
independent string on success or ``null`` on malformed input. Encoding
preserves embedded zero bytes. See the `file declarations <StandardLibrary/src/Files.co>`_,
`path type <StandardLibrary/src/Paths.co>`_, and `UTF-8 module <StandardLibrary/src/Strings.co>`_.

Use library sources
-------------------

The compiler finds the bundled sources in ``lib/cloth/stdlib`` relative to
its executable. To use the sources in this checkout, pass
``--stdlib Stdlib/StandardLibrary/src``. The frontend checks reachable
modules together.
