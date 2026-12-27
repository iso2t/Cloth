.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth Standard Library
======================

The standard library's `build.k <build.k>`_ declares the
`StandardLibrary module <StandardLibrary/module.k>`_. Its source root is
``StandardLibrary/src/``. Use ``std::math#sqrt(9.0)``, ``std::math#PI`` or
``std::console#input()`` without any imports. For shorter names,
``using std::math;`` makes ``std::sqrt`` and ``std::PI`` available.
Add ``using namespace std;`` to use the imported names directly. See
`Namespaces and imports <../../Documentation/language/source/Namespaces.rst#standard-library-components>`_.

.. code-block:: text

   using std::console;
   using std::math;
   using namespace std;

   pub fn main() {
       println(sqrt(9.0) -> int);
   }

This prints ``3``. Each component defines its functions, types, and constants
inside a ``namespace std { ... }`` block. For example, `std/math.co
<StandardLibrary/src/std/math.co>`_ declares ``sqrt`` and ``PI`` in that block.
The import path selects the file, and the namespace gives callers the names
``std::sqrt`` and ``std::PI``.

Shipped components include ``collections``, ``console``, ``files``, ``hash``, ``math``, ``memory``,
``numeric``, ``paths``, ``primitive``, ``random``, ``strings``, and ``system``.
To select just ``std::PI`` and ``std::sqrt``, write ``using std::math: PI, sqrt;``.
To use ``math::PI`` and ``math::sqrt`` in this file, add an
`import alias <../../Documentation/language/source/Namespaces.rst#import-aliases>`_
with ``using math = std::math: PI, sqrt;``.
You can also `group components
<../../Documentation/language/source/Namespaces.rst#grouping-files>`_ and
rename individual members. For example,
``using std::{ console: println, math: root = sqrt };`` gives you
``std::println`` and ``std::root``.
See the `runnable namespace example
<../Tests/Frontend/Driver/Inputs/stdlib-namespace.co>`_.

The frontend checks each imported component and its dependencies. Opening
``std`` changes name lookup in the current file. Runtime heap use depends
on executed code, such as allocating a collection or growing its storage.

Import ``std::memory`` to transfer a class instance, array or struct with
``std::move(value)``. For a required field or array element, provide its
replacement with ``std::move(source, replacement)``. Cloth automatically
releases owned values at scope exit. See `Object ownership
<../../Documentation/language/objects/Ownership.rst>`_.

``List<T>`` stores independent values and supports iteration through
``Snapshot<T>``. Appending a named class instance stores an alias.
Appending a new instance or passing ``std::move(item)`` gives that entry
ownership. See `standard collection ownership
<../../Documentation/language/objects/Ownership.rst#standard-collections>`_.
Every entry in ``OwningList<T>`` must own a class instance. Use
``list.append(Item::new(42))`` or ``list.append(std::move(item))``.
Reads and snapshot iteration give visitors. ``removeAt`` returns the
owner and ``clear`` destroys entries in order. The module also exports ``Deque``,
``Queue``, and ``Stack``. See the `collection iteration guide
<../../Documentation/language/statements/ControlFlow.rst#collection-iteration>`_
and the `ownership rules <../../Documentation/language/objects/Ownership.rst#owning-lists>`_.

Import ``std::collections`` to use ``std::Set``. A new set is empty.
``add(value)`` returns ``true`` when it inserts a value and ``false`` when an
equal value is already present. ``contains(value)`` tests membership, and
``remove(value)`` returns whether it removed an entry. Each lookup scans in
insertion order using Cloth's ``==``. Adding a fresh struct with the same
field values finds the existing element under the
`default equality rules <../../Documentation/language/expressions/Operators.rst#default-equality>`_.

.. code-block:: text

   using std::collections;

   fn<bool> acceptsOnce() {
       def names = std::Set<string>::new;
       bool first = names.add("Ada");
       bool again = names.add("Ada");
       return first && !again;
   }

``size()`` counts entries, ``isEmpty()`` tests for zero entries, and
``clear()`` removes them all. Iteration takes a snapshot in insertion
order. Removing and re-adding a value places it last in the next snapshot.
See the `native Set regression <../Tests/Frontend/Driver/stdlib-set.co>`_.

The same component provides ``std::Map``. A new ``Map<K, V>`` is empty.
``set(key, value)`` scans the entries using the key's ``==``. It appends a
new key or replaces the value of an equal key, keeping the original key
and its position. Only the key type needs to support equality.

For the ``Point`` and ``UserKey`` types in the
`operator guide <../../Documentation/language/expressions/Operators.rst#default-equality>`_,
setting keys ``{7, 1}`` and ``{7, 2}`` creates two entries in
``Map<Point, string>``. In ``Map<UserKey, string>``, the same calls update
one entry because both keys have ID 7.

``get(key)`` returns the stored value or ``null`` when the key is missing.
When the value type itself is nullable, use ``containsKey(key)`` to
distinguish a stored ``null`` from a missing entry.

.. code-block:: text

   using std::collections;

   fn<bool> pendingScore() {
       def scores = std::Map<string, int?>::new;
       scores.set("Ada", null);
       bool pending = scores.containsKey("Ada") && scores.get("Ada") == null;
       return pending;
   }

``remove(key)`` returns whether it found and removed an entry. ``size()``
counts entries, ``isEmpty()`` checks for zero entries, and ``clear()``
removes them all. Iteration yields ``MapEntry<K, V>`` values with public
``key`` and ``value`` fields in insertion order. See the
`native Map regression <../Tests/Frontend/Driver/stdlib-map.co>`_.

With ``using std::console;``, ``std::println("ready")`` writes to
standard output and ``std::println("warning", std::ConsoleStream.Stderr)`` writes to
standard error. ``print`` accepts the same stream choices and omits the
newline. ``eprint`` and ``eprintln`` are shortcuts for standard error.
``input`` reads a line from standard input. See
`std/console.co <StandardLibrary/src/std/console.co>`_ and the
`console I/O guide <../../Documentation/language/expressions/Builtins.rst#text-input-and-output>`_.

With ``using std::system;``, ``std::exit(7)`` ends the process with status 7
and highlights the call on standard error. Status zero skips the diagnostic.
Pass a second argument to write a reason to standard output before exiting.
Both forms skip user destructors for live instances. Return from ``main``
to run normal cleanup.
See `Ending the process <../../Documentation/language/expressions/Builtins.rst#ending-the-process>`_.

Pointers and references in library code
---------------------------------------

Spell out the type of a borrowed local or parameter. For example,
``char& scalar = scalars[i];`` names an array element so assigning to
``scalar`` updates that element. Use ``int<64>* p := &seed;`` to keep
the address of a seed and ``*p`` to access it. For a read-only borrow,
use ``final T&`` on a reference parameter or ``const T*`` on a pointer.
Use value parameters for inputs that callers can supply as literals or
computed expressions. See the `reference parameter rules
<../../Documentation/language/expressions/Calls.rst#reference-parameters>`_.

With ``using std::hash;``, callers can pass a mutable ``int<64>`` seed
as ``std::mix64(seed)`` or take its address with ``std::mix64(&seed)``. Both forms
store the second multiplication result in the seed and return the value
after the final XOR. See the `native hash test
<../Tests/Frontend/Driver/stdlib-hash.co>`_.

Validate the library sources
----------------------------

Run these commands from ``Compiler/Stdlib/`` in the checkout. Use ``mingw32-make``
in place of ``make`` on Windows with MinGW.

.. code-block:: sh

   make -C ../.. run
   make -C ../.. test-file CASE=Compiler/Tests/Frontend/Semantic/stdlib-modules.test
   make -C ../.. test-file CASE=Compiler/Tests/Frontend/Driver/stdlib-native.test

The first command checks the `library entry <StandardLibrary/src/Library.co>`_
and all its component imports. The second checks the entry and imports every
other shipped module from a separate consumer at each supported target width. The
third links and runs consumers of the collection, math, text, path, and
file modules. See the `full-library fixture
<../Tests/Frontend/Semantic/stdlib-modules.test>`_ and the
`test prerequisites <../../Documentation/contributing/Testing.rst#test-dependencies>`_.

To run the collection example from the repository root, compile the consumer
and link its object with the runtime archive for the target.

.. code-block:: sh

   build/cloth --kind executable --src Compiler/Tests/Frontend/Driver/Inputs/stdlib-collections.co --emit-object build/collections.o
   cc build/collections.o "build/lib/cloth/$(build/cloth --print-target)/libcloth_runtime.a" -o build/collections

Running ``build/collections`` prints ``40`` and ``2`` on separate lines as the
owned children are destroyed, then exits with status 42. On Windows use
``build/cloth.exe``, MinGW ``gcc``, and ``build/collections.exe``, adding
``-lshell32`` to the link command. For the text and file link inputs,
see the `runtime dependencies <../../Documentation/compiler/driver/Objects.rst#runtime-dependencies>`_.

Check a single module
~~~~~~~~~~~~~~~~~~~~~

To check edits to ``std::strings``, save this one-line consumer as
``build/check.co`` in the repository checkout.

.. code-block:: text

   using std::strings;

From the repository root, run the checks against the working copy of the
standard library. On Windows use ``build/cloth.exe``.

.. code-block:: sh

   build/cloth --kind library --stdlib Compiler/Stdlib/StandardLibrary/src --target-bits 32 --src build/check.co
   build/cloth --kind library --stdlib Compiler/Stdlib/StandardLibrary/src --target-bits 64 --src build/check.co

A successful check prints nothing and exits with status 0. Passing
``std/strings.co`` directly to ``--src`` reports ``C3136`` because the decoder's
``text.utf8.decode`` intrinsic requires an import from the selected standard
library. To check another module, change the import in ``check.co`` to
``using std::files;``, ``using std::collections;``, or ``using std::math;``.

Strings, characters, and booleans
---------------------------------

``String``, ``Char``, and ``Bool`` supply methods on the primitive types
``string``, ``char``, and ``bool``. With the standard library selected, a call
such as ``text.trim()`` needs no import. String indices count Unicode scalar
values, and ``split`` accepts either a character or a string separator.
See the `primitive declarations <StandardLibrary/src/std/primitive.co>`_
and the `method reference <../../Documentation/language/expressions/Builtins.rst#character-and-string-methods>`_.

Numbers and math
----------------

The standard library prelude makes ``Number`` available in every source file.
Use it in a bound such as ``fn<T> twice<T: Number>(T value) = value + value;``.
Signed and unsigned integers, target-sized integers, and floating-point
types satisfy this interface. A numeric type parameter retains its caller's
exact type. Classes can implement ``Number`` explicitly and provide the
operators their callers use. See the `prelude <StandardLibrary/src/std/prelude.co>`_.

The prelude also supplies ``Range<T>``. Import ``std::range`` to construct
bounds with ``std::range(start, end)`` or include the end with
``std::range(start, end, inclusive = true)``. Both the factory and the
``..`` and ``..=`` operators produce the same `range struct
<StandardLibrary/src/std/range.co>`_. A ``for`` loop reads its bounds once
and advances the counter at the endpoint's numeric width.

The library declares ``abs``, ``clamp``, ``signum``, and ``::str`` on both
``Integer`` and ``Float``. Integers also provide ``smaller``, ``leadingZeros``,
``trailingZeros``, and ``toStringRadix``. In a method signature, ``self``
preserves the receiver's exact type. See the `Cloth declarations
<StandardLibrary/src/std/numeric.co>`_ and the `numeric method reference
<../../Documentation/language/expressions/Builtins.rst#standard-library-numeric-methods>`_.

``std::math`` exports the ``float<64>`` constants ``E``, ``PI``, and ``TAU``.
Its angle conversions, ``toRadians(degrees)`` and ``toDegrees(radians)``,
each take and return ``float<64>``. For example, ``toRadians(180.0)`` gives
π radians, and ``toDegrees(PI / 2.0)`` gives 90 degrees.

``std::factorial(n)`` multiplies the integers from 2 through ``n``.
It returns 1 for 0 and 1. A negative input calls ``std::exit`` with status
``-1`` and the message "Factorial is undefined for negative numbers."
The input and result share a signed integer type of at least 2 bits so it
can represent 1. Multiplication wraps at that width. For example,
``std::factorial(12)`` gives 479001600.
Use ``std::factorial<int<64>>(20)`` to fit 20! in the result.
The `wide integer test <../Tests/Frontend/Driver/integer-decimal.co>`_
prints all 2,568 digits of 1000! using ``std::factorial<int<8531>>(1000)``.

With ``using std::math;``, ``std::sqrt(9.0)`` returns ``3.0``. It takes
and returns a ``float<64>`` and preserves
signed zero, positive infinity, and NaN. Negative inputs, including
negative infinity, yield NaN.

``sin(radians)``, ``cos(radians)``, and ``tan(radians)`` take angles in radians.
For example, ``std::sin(std::toRadians(30.0))``
is approximately ``0.5``. An infinite angle yields NaN.

``asin(x)`` and ``acos(x)`` accept values from −1 to 1 inclusive and yield
NaN outside that interval. Their results are in [−π/2, π/2] and [0, π],
respectively. ``atan(x)`` returns an angle in [−π/2, π/2], including the
endpoints for negative and positive infinity.

``atan2(y, x)`` takes the vertical coordinate first and returns the angle
from the positive x-axis in [−π, π]. On the negative x-axis, the sign of
zero selects the endpoint. For example, ``atan2(+0.0, -1.0)`` returns π
and ``atan2(-0.0, -1.0)`` returns −π. All seven trigonometric functions
take and return ``float<64>`` and propagate NaN. When linking math code by
hand on Unix, put ``-lm`` after the object file. See the
`math functions <StandardLibrary/src/std/math.co>`_.

Parsing signed decimal integers
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Import ``std::strings`` to use ``std::parse``. The destination chooses the signed
integer type, or you can write it explicitly.

.. code-block:: text

   using std::strings;

   fn<int?> count(string text) = std::parse(text);
   fn<bool> fitsByte(string text) = std::parse<int<8>>(text) != null;

``parse`` accepts ASCII decimal digits with an optional leading ``+`` or
``-``. It returns ``null`` for empty input, a sign alone, whitespace, other
characters, or a value outside the destination's range. For example,
``parse<int<8>>("-128")`` succeeds and ``parse<int<8>>("128")`` returns
``null``. ``isize`` uses the selected target's width. See the
`calculator <../../examples/calculator/Console/src/main.co>`_ and the
`parser regression <../Tests/Frontend/Driver/Inputs/stdlib-parse.co>`_.

Random numbers
--------------

Import ``std::random`` and keep a mutable ``std::Random`` for a sequence of
draws. The seed and order of calls determine the results. Zero is a valid
seed. Copying the generator gives you an independent copy at the same
position in the sequence.

.. code-block:: text

   using std::random;

   pub fn<int> main() {
       def rng = std::Random.seeded(0);
       int roll := rng.nextInt(1..=6);
       int<12> offset := rng.nextInt<int<12>>(min = -20, max = 20);
       unsigned int<97> bits := rng.nextUInt();
       usize index := rng.nextUInt<usize>(0..100);
       float<16> fraction := rng.nextFloat();
       float<64> temperature := rng.nextFloat<float<64>>(-5.0..10.0);
       return roll;
   }

This program returns 4. Use ``std::Random.seeded`` for signed seeds and
``std::Random.seededUnsigned`` for unsigned seeds. The generator folds wide
seeds into a 64-bit SplitMix64 state. Wider results combine consecutive
words from the same stream. Use it for repeatable tests and simulations.
Its output is predictable and unsuitable for secrets.

Choosing bounds
~~~~~~~~~~~~~~~

* ``nextInt<T>()`` and ``nextUInt<T>()`` accept signed and unsigned integers
  respectively, including ``isize``, ``usize``, and widths from 1 through 65,536 bits.
  Each omitted bound defaults to the corresponding type limit.
  For example, ``rng.nextInt<int<8>>(min = 0)`` draws from 0 through 127.
  The generator combines as many words as the interval needs and retries
  excess offsets to avoid modulo bias.
* ``nextFloat<T>()`` draws from 0 inclusive to 1 exclusive. It uses 11, 24,
  or 53 random bits for ``float<16>``, ``float<32>``, or ``float<64>``.
  Custom widths use a 53-bit draw. For types wider than 64 bits,
  the generator scales the draw at the destination width.
  Both bounds must be finite. If rounding hits an excluded upper bound,
  the generator draws again.
* With separate ``min`` and ``max`` arguments, ``inclusive`` controls the upper
  bound. It defaults to ``true`` for integers and ``false`` for floats.
  All three methods also accept a range. Use ``low..high`` to exclude
  ``high`` or ``low..=high`` to include it. The lower bound is always included.

For input that could be invalid, call ``tryNextInt``, ``tryNextUInt``, or
``tryNextFloat`` with the same arguments. These methods return
``null`` for reversed bounds, empty intervals, or non-finite endpoints.
Pass potentially non-finite floats separately because Cloth checks them
when constructing a range. A closed interval with equal bounds returns
that value. Neither invalid bounds nor equal bounds advance the generator.
The ordinary methods call ``std::exit(1, ...)`` on invalid bounds.

Other draws
~~~~~~~~~~~

``rng.nextBool()`` gives a fair coin flip. Pass a probability from 0 to 1
inclusive, as in ``rng.nextBool(0.25)``, to choose the chance of ``true``.
An invalid probability exits with status 1. ``rng.nextBytes(count)`` returns
an ``unsigned int<8>[]``, taking each word's most significant byte first.

For a single draw, ``std::nextInt(500)``, ``std::nextUInt<usize>(42, 0..10)``,
and ``std::nextFloat<float<64>>(42, min = -1.0, max = 1.0)`` each start a
fresh generator. The first argument is the seed. The integer functions
use the same type for the seed and the result. The float function takes
a signed seed. Write ``std::nextFloat<float<64>, _>(seed)`` to infer the
seed's width when specifying the float type. A generator lets you choose
the seed and result widths independently.

See the `Cloth implementation <StandardLibrary/src/std/random.co>`_,
`sequence and bounds tests <../Tests/Frontend/Driver/stdlib-random.co>`_,
and `maximum-width test <../Tests/Frontend/Driver/stdlib-random-wide.co>`_.

MD5 checksums
-------------

Import ``std::hash`` to compute a legacy MD5 checksum with ``std::md5``.
It takes an ``unsigned int<8>[]`` and returns the 16 digest bytes in an
``unsigned int<8>[16]``. For text, also import ``std::strings``
and call ``std::md5(std::encodeUtf8("abc"))``. In hexadecimal, the result is
``900150983cd24fb0d6963f7d28e17f72``. See the
`Hash module <StandardLibrary/src/std/hash.co>`_ and the
`native hash tests <../Tests/Frontend/Driver/stdlib-hash.co>`_.

Paths, files, and text
----------------------

``pathOf(string spelling)`` constructs a ``Path`` whose public ``spelling``
field holds the supplied string. ``pathOf("assets").join("logo.png")``
returns a new ``Path`` spelled ``assets/logo.png``. Joins use ``/`` as the
separator. A trailing ``/`` on the base supplies the separator, and a child
starting with ``/`` supplies the whole path. An empty component yields the
other spelling. Components such as ``.`` and ``..`` keep their spelling.

Pass the result directly to ``File::new``. Its ``std::Path path`` parameter
stores the path as a private, final field. The ``string`` overload calls
``pathOf`` and delegates to the same constructor.
See the `path join example <../Tests/Frontend/Driver/Inputs/stdlib-path-join.co>`_.

``path.isDirectory()`` looks up the path and returns a ``bool?``. It returns
``true`` for a directory and ``false`` for a regular file or a missing path.
Other lookup errors return ``null``, including denied access, an empty
spelling, or a spelling containing a NUL. See the
`directory query example <../Tests/Frontend/Driver/Inputs/stdlib-path-directory.co>`_.

An `exhaustive match <../../Documentation/language/statements/ControlFlow.rst#exhaustiveness-and-reachability>`_
can give each of the three results its own message.

.. code-block:: text

   using std::paths;

   fn<string> describe(std::Path path) = path.isDirectory()... {
       when true = "directory";
       when false = "file or missing path";
       when null = "lookup failed";
   };

``path.entries()`` returns a ``string[]?`` containing the names of the
directory's immediate children in unspecified order. It skips ``.`` and
``..`` and includes other names beginning with a dot. Use ``path.join(name)``
to build a child's path. An empty directory returns ``[]``. The search
closes before the call returns. A missing path, a regular file, a name
that cannot be represented as a Cloth string, or a failure to open, read
or close the directory returns ``null``. See the
`directory listing example <../Tests/Frontend/Driver/Inputs/stdlib-path-entries.co>`_.

.. code-block:: text

   using std::paths;
   using std::files;
   using std::strings;
   using namespace std;

   fn<Path> manifest() = pathOf("module.k");
   fn<File> reader(Path path) = File::new(path);
   fn<FileError?> openFile(File file) = file.open();
   fn<FileError?> openWriter(File file) = file.open(FileMode.Write);
   fn<FileError?> writeBytes(File file, unsigned int<8>[] bytes) = file.write(bytes);
   fn<unsigned int<8>[]?, FileError?> chunk(File file, usize limit) = file.read(limit);
   fn<FileError?> reposition(File file, int<64> byteOffset) = file.seek(byteOffset);
   fn<FileError?> closeFile(File file) = file.close();
   fn<unsigned int<8>[]> asBytes(string text) = encodeUtf8(text);
   fn<string?> asText(unsigned int<8>[] bytes) = decodeUtf8(bytes);

``file.open()`` and ``file.open(FileMode.Read)`` open an existing file for
binary reading. ``file.open(FileMode.Write)`` creates a file or truncates
an existing file to zero bytes as soon as it opens. Both modes return
``null`` on success. Opening an already-open ``File`` returns
``FileError.AlreadyOpen`` and preserves its contents and position. Other
open errors are ``InvalidPath``, ``NotFound``, ``PermissionDenied``, and
``OpenFailed``.

``file.read(maxBytes)`` returns a nullable byte array and a nullable error.
At end of file it returns an empty byte array and ``null``. On a write-only
stream it returns ``(null, FileError.ReadFailed)``.

``file.write(bytes)`` writes an ``unsigned int<8>[]`` at the current byte
position. It returns ``null`` when the stream accepts the whole array,
including an empty array. A write to a read-only stream or a failed write
returns ``FileError.WriteFailed``. A partial write can leave a prefix of the
array in the file. Check the result of ``close()`` as well, because output
can be buffered. See the
`binary write example <../Tests/Frontend/Driver/Inputs/stdlib-file-write.co>`_.

``file.seek(byteOffset)`` takes an ``int<64>`` byte offset from the start
of the file. It returns ``null`` on success and clears the end-of-file
indicator. After ``file.seek(1)``, the next ``file.read(1)`` reads the
second byte. Seeking past the end of a regular file leaves the next read
empty. A negative offset or a stream that rejects the seek produces
``FileError.SeekFailed``.

``file.close()`` releases the stream, returning ``null`` on success or
``FileError.WriteFailed`` if flushing or closing the output stream fails.
On a closed ``File``, ``close()``, ``seek(byteOffset)``, and ``write(bytes)``
return ``FileError.NotOpen``. A read returns
``(null, FileError.NotOpen)``. Reopening the same ``File`` starts at the
first byte. Destroying a ``File`` also closes any open stream. See the
`file declarations <StandardLibrary/src/std/files.co>`_,
`path type <StandardLibrary/src/std/paths.co>`_, and
`file I/O test <../Tests/Frontend/Driver/Inputs/stdlib-io.co>`_.

UTF-8 decoding returns an independent string on success or ``null`` on
malformed input. Encoding preserves embedded zero bytes. See the
`UTF-8 module <StandardLibrary/src/std/strings.co>`_.

Use library sources
-------------------

The compiler finds the bundled sources in ``lib/cloth/stdlib`` relative to
its executable. To use the sources in this checkout, pass
``--stdlib Compiler/Stdlib/StandardLibrary/src``. The frontend checks reachable
modules together.
