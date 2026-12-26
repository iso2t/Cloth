.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Console functions, exit, and primitive methods
==============================================

``println`` writes a line to standard output by default. ``exit`` ends the process.
This program prints ``1`` to standard output, highlights the exit call on
standard error, and exits with status 7.

.. code-block:: text

   using std::console;
   using std::system;

   pub fn<int> main() {
       std::println(1);
       std::exit(7);
   }

Printing a line
---------------

``println()`` writes a newline. Passing a printable value writes its text
followed by a newline. For example, ``println(true)`` writes
``true``, and ``println([40, 2])`` writes ``[40, 2]``. To link and run
a program using ``println``, see `Run your first Cloth program
<../../getting-started/FirstProgram.rst>`_.

Text input and output
---------------------

Import the console component with ``using std::console;``. Write
``std::print`` or add ``using namespace std;`` to call ``print`` directly.
The console functions take positional arguments.

``print(value)`` writes the value's text. ``println(value)`` also writes a
newline. Both use the same ``::str`` formatter as string interpolation.
Pass several printable values separated by commas to write their text in
order. The values can have different types. For example,
``println("count=", 3, '!')`` writes ``count=3!`` followed by one newline.
Include any spaces or separators in the arguments. A null value contributes
empty text. An array counts as one printable value and retains its brackets.
Struct arguments follow Cloth's usual value semantics.
A formatter that updates a struct field changes the copy passed to the
console function.

``print`` and ``println`` accept a final ``ConsoleStream`` after the values,
as in ``println("warning ", 3, ConsoleStream.Stderr)``. Omit it to use
``ConsoleStream.Stdout``. Pass ``ConsoleStream.Stderr`` to write to standard
error for that call. To write just a newline to either stream, use
``println(stream)``.

.. code-block:: text

   using std::console;
   using namespace std;

   fn report(string message, ConsoleStream stream) {
       println(message, stream);
   }

   pub fn<int> main() {
       report("warning", ConsoleStream.Stderr);
       println("ready");
       return 0;
   }

``eprint`` and ``eprintln`` accept the same printable values and write to
standard error. Likewise, ``eprintln()`` calls
``println(ConsoleStream.Stderr)``. This program writes one ``warning`` line
to standard error and exits with status 0.

.. code-block:: text

   using std::console;

   pub fn<int> main() {
       std::eprint("warn");
       std::eprintln("ing");
       return 0;
   }

The `console driver test <../../../Compiler/Tests/Frontend/Driver/stdlib-console.test>`_
checks the two output streams independently.

``input(prompt)`` accepts any printable value, formats it once, and flushes
the prompt before reading a line. For example, ``input(42)`` displays ``42``.
``input()`` and ``input(null)`` read silently. The result is ``string?``.
When reading from a file or pipe, LF and CRLF end a line. An embedded
Ctrl-Z (``U+001A``) is part of the text. A final line without a newline is
returned before the next call reports end of input.
A blank line yields ``""``. End of input and malformed UTF-8 yield ``null``.

Use a `named match subject <../statements/ControlFlow.rst#naming-the-subject>`_
to read one line and use it in both a guard and a greeting.

.. code-block:: text

   using std::console;

   fn<string> greeting() = std::input()... name {
       when null = "No input";
       when _ |name.isBlank()| = "Hello, guest!";
       when _ = #"Hello, {name}!";
   };

The first arm handles ``null``, so the guard can call ``name.isBlank()``
directly. An empty line or a line containing only whitespace gets the
guest greeting. Typing ``Ada`` gives ``Hello, Ada!``.

Formatting a string
-------------------

Import ``std::format`` to format values with a percent-delimited pattern.
Each conversion consumes the next argument. ``%%`` writes a literal percent
and consumes none. The result is a ``string``.

.. code-block:: text

   using std::format;

   fn<string> progress(int<12> count, float fraction) =
       std::format("%i samples at %.2f%%", [count, fraction * 100.0]);

``progress(7, 0.125)`` returns ``"7 samples at 12.50%"``. The list can
contain different types. You can also pass individual arguments after
the pattern, or pass a fixed or growable array to supply its elements.
Pass ``[items]`` with ``"%s"`` to format an array as a single value.

* ``%i`` and ``%d`` format a decimal integer of any width or signedness.
  ``%u`` requires an unsigned integer. ``%b``, ``%o``, ``%x`` and ``%X``
  write binary, octal and hexadecimal digits. Negative integers keep their sign.
* ``%f`` writes fixed-point, ``%e`` writes scientific notation and ``%g``
  chooses a compact decimal representation. Uppercase forms are also
  available. Each accepts any Cloth float width. The default precision is
  six. In ``%.2f`` precision counts decimal places. In ``%.3g`` it counts
  significant digits.
* ``%s`` uses the same ``::str`` conversion as interpolation, including a
  user-defined formatter. ``%c`` writes one ``char``. A text field's width
  and string precision count Unicode scalars. For example, ``%-4.2s``
  formats ``"λ😀z"`` as ``"λ😀  "``.

An optional width sets a minimum field size. The ``-`` flag aligns left.
For numbers, ``0`` pads with zeros, ``+`` requests a sign and a space
reserves a sign position. ``#`` requests a base prefix for nondecimal
integers or the alternate floating-point form. Integer precision gives
the minimum number of digits. For example, ``%#08x`` formats 42 as
``0x00002a``.

The compiler checks known patterns for syntax, argument count and type
compatibility. It recognizes concatenations of known strings, casts from
``string`` to ``string``, and immutable locals initialized with known text.
An ``if`` expression has a known pattern when every arm that can reach the
call yields the same known string. For example, the compiler checks
``if (true) "%i" else "%s"`` as ``"%i"``. The guard still runs once.

The compiler checks each specifier against the type the formatter
receives after argument conversion.
For example, ``std::format<bool>("%s", 2)`` returns ``"true"``, and using
``"%i"`` here produces a compile-time error. A dynamic pattern or array length
is checked at runtime. A type mismatch reports the argument position,
specifier and type. See the `format module
<../../../Compiler/Stdlib/StandardLibrary/src/std/format.co>`_ and the
`formatting tests <../../../Compiler/Tests/Frontend/Driver/stdlib-format.test>`_.

Ending the process
------------------

Import ``std::system`` to use ``std::exit``. Add ``using namespace std;``
to call it as ``exit``. The one-argument form evaluates its integer code once, converts it to a
signed 32-bit ``int`` on either target width, and flushes buffered output.
Calling it inside a helper ends the whole process. Windows exposes the
32-bit exit status. Unix exposes its low eight bits.

Neither overload unwinds active scopes. User destructors for live
instances are skipped, including when the exit code is zero. To run
`normal scope cleanup <../objects/Ownership.rst#scope-exit-and-process-termination>`_,
return a status from ``main``.

When the converted status is nonzero, the program writes diagnostic
``C5000`` to standard error. It shows the requested status and highlights
the ``exit`` token in the source line that ran. Status zero skips the
diagnostic. Returning an integer from ``main`` also skips it.

In ``std::exit(code, reason)``, both arguments evaluate once in source
order. The reason is a ``string?``. If either argument returns
from the enclosing function or calls ``std::exit`` itself,
execution follows that transfer immediately. After both arguments
produce values, the call writes the message's UTF-8 bytes to standard
output and exits. An embedded null byte is part of the output. To end
the message with a newline, include one in the string. An empty string
or ``null`` writes zero bytes. If the output stream reports a write or flush error,
the runtime reports it on standard error and exits with status 1.

See the `system module <../../../Compiler/Stdlib/StandardLibrary/src/std/system.co>`_,
`message example
<../../../Compiler/Tests/Frontend/Driver/Inputs/process-exit-message.co>`_ and `process exit tests
<../../../Compiler/Tests/Frontend/Driver/process-exit.test>`_. The `object-file guide
<../../compiler/driver/Objects.rst#runtime-dependencies>`_ lists the runtime
sources for linking.

Character and boolean conversion
--------------------------------

Call ``toInt()`` on a ``char`` to get its Unicode code point. On a
``bool``, the method returns 1 for ``true`` and 0 for ``false``.

Numeric methods
---------------

``abs()`` and ``clamp(low, high)`` return the receiver's numeric type.
``signum()`` returns an ``int``. The signed minimum has no positive absolute
value at the same width. A lower clamp bound greater than its upper bound
is invalid. For floats, NaN is invalid as a clamp bound or as the receiver
of ``signum()``.

On an integer, ``leadingZeros()`` and ``trailingZeros()`` return a ``usize``
count at the integer's declared width. ``toStringRadix(base)`` takes an
``int`` from 2 through 36 and returns a ``string``.

.. _standard-library-integer-methods:

Standard-library numeric methods
--------------------------------

With the standard library selected, ``a.smaller(b)`` returns the lesser of
two integers of the receiver's type. For example, on an ``unsigned int<65>``
the comparison is unsigned and the result has all 65 bits. The same methods
are available on ``isize`` and ``usize``.

The compiler loads ``Integer`` and ``Float`` from ``std/numeric.co``
under the selected standard library root. The methods and formatters
declared by these bindings are available on numeric receivers without
an import. In a type annotation, ``self`` includes the receiver's exact
width and integer signedness. In ``smaller``, ``self < other`` compares the
receiver with the argument. The ``::str`` provider uses the same base-10
conversion as ``toStringRadix(10)``.

.. code-block:: text

   pub typedef<intrinsic "primitive.integer"> Integer : Number {
       pub mt<self> smaller(self other) = if (self < other) self else other;
       pub mt<string> toStringRadix(int radix) = intrinsic "integer.to_string_radix";
       pub operator ::str() -> string = intrinsic "integer.format";
   }

``Float`` binds ``"primitive.float"`` at every floating-point width.
Its ``clamp`` and ``signum`` are written in Cloth. Its ``abs`` clears
the sign bit, turning negative zero into positive zero. For both families,
``value::str``, printing, and string interpolation use the family's formatter.
See the `numeric declarations
<../../../Compiler/Stdlib/StandardLibrary/src/std/numeric.co>`_ and the
`native examples <../../../Compiler/Tests/Frontend/Driver/Inputs/numeric-methods.co>`_.

The default float formatter writes the fewest significant decimal digits
that round back to the stored value at its original width. For example,
``println(1.543)`` prints ``1.543``, while a ``float<64>`` holding
``1.0000000000000002`` keeps its final digit. Negative zero prints as ``-0``.
All widths use scientific notation for decimal exponents below -4. At the
upper end, scientific notation starts at exponent 5 for ``float<16>``, 9
for ``float<32>``, and 17 for ``float<64>``. At other widths the threshold
is two plus the integer part of ``p × log10(2)``, where ``p`` includes
the implicit leading bit. See the
`float formatting examples <../../../Compiler/Tests/Frontend/Driver/float-format.co>`_.

Character and string methods
----------------------------

The compiler loads ``std/primitive.co`` from the selected standard
library. Its ``String``, ``Char``, and ``Bool`` declarations provide methods
on ``string``, ``char``, and ``bool`` without an import. In their method
signatures, ``self`` denotes the corresponding primitive type. Printing,
interpolation, and explicit ``value::str`` require the formatter declared
on that type.

A ``char`` supplies the boolean tests ``isWhitespace()``, ``isLetter()``,
``isDigit()``, ``isLetterOrDigit()``, ``isUpperCase()``, and ``isLowerCase()``.
Both ``char`` and ``string`` supply ``toUpperCase()`` and ``toLowerCase()``,
returning the same type as the receiver.

* ``isEmpty()``, ``isBlank()``, ``contains(text)``, ``startsWith(text)``,
  and ``endsWith(text)`` return ``bool``. The text argument is a ``string``.
* ``charAt(index)`` takes a ``usize`` and returns a ``char``.
  ``substring(a, b)`` takes two ``usize`` arguments and returns a ``string``.
  ``indexOf(text)`` and ``lastIndexOf(text)`` return an optional index, ``usize?``.
* ``toChars()`` returns ``char[]``. ``split(separator)`` accepts a ``char`` or a
  ``string`` and returns ``string[]``.
* ``replace(old, new)`` replaces non-overlapping matches from left to right.
  When ``old`` does not occur, it returns the original string without
  allocating. ``replaceFirst(old, new)`` replaces the first match.
  Both methods take two strings and return a string.
* ``removePrefix(text)`` and ``removeSuffix(text)`` each take and return a string.
* ``trimStart()`` removes leading whitespace, ``trimEnd()`` removes trailing
  whitespace, and ``trim()`` removes both. They use the same Unicode whitespace
  test as ``isWhitespace()`` on a ``char``. In native code, a nonempty result
  shares the original string's UTF-8 storage.

Strings share immutable UTF-8 storage. A nonempty substring keeps the
original bytes alive after the source variable is reassigned or leaves
scope. The runtime frees dynamically produced bytes when their last
reference is released. See the `streaming input example
<../../../Compiler/Tests/Frontend/Driver/string-lifetime.co>`_.

Indices and substring bounds count Unicode scalar values. The substring
includes the start and stops before the end. A missing search result is
``null``. Case conversion uses Unicode simple case mappings.
An empty separator splits before the first scalar, between adjacent
scalars, and after the last. With an empty search string, ``replace()``
inserts the replacement at each of those positions and ``replaceFirst()``
inserts it at the beginning. See the `Cloth implementations
<../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_ and
`native examples <../../../Compiler/Tests/Frontend/Driver/Inputs/primitive-text.co>`_.

For a call on a nullable receiver, see `Member access
<Access.rst>`_. The `built-in call tests
<../../../Compiler/Tests/Frontend/Driver/primitive-text.test>`_ exercise
the source signatures. For the forms that generate native code, see
`Source checks and native code
<../../compiler/driver/Objects.rst#source-checks-and-native-code>`_.

Encoding and decoding UTF-8
---------------------------

Use ``using std::strings;`` to import the text functions.
``std::encodeUtf8(text)`` returns an ``unsigned int<8>[]`` containing exactly the
UTF-8 bytes of the string.
An empty string produces an empty array. An embedded ``\0`` contributes
one zero byte, so ``std::encodeUtf8("A\0é")`` returns ``[0x41, 0x00, 0xC3, 0xA9]``.
``std::decodeUtf8(bytes)`` returns a ``string?`` and yields ``null`` for malformed
UTF-8. See the `native round-trip example
<../../../Compiler/Tests/Frontend/Driver/utf8-encoding.co>`_.
