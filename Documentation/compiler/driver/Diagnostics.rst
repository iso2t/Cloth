.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Reading compiler diagnostics
============================

Run ``cloth --src file.co`` to check a source file. On a source error,
Cloth writes to standard error and exits with status 1. The report gives
a stable Cloth code, a message and, when source is available, the location
that triggered it. A second label can point into another file, such as an
imported declaration. The numeric part of a code identifies its entry
in the `diagnostic code registry <../../../Compiler/Diagnostics/src/api.co>`_.

Omitting a required option value, such as the path after ``--src``, reports
``C0002``. An unsupported value for ``--kind``, ``--emit``, or ``--target-bits``
reports ``C0003``. If the source file is missing or cannot be read, the driver
reports ``C0010`` and includes its path.

Both ``--module-name NAME`` and ``--extern NAME=SOURCE`` require a single
Cloth identifier as ``NAME``. If the name is a reserved word such as ``fn``
or contains an invalid character such as ``@``, the driver reports
``C0003`` and names the option.
For ``--extern``, a missing ``=``, an empty module name, or an empty source
path also reports ``C0003``.

``--module-name`` applies only to library builds. Using it with
``--kind executable`` reports ``C0017``. If a library binds its own name
with ``--extern``, the driver reports ``C0017`` and names the library.

Each ``--extern`` module name may appear once. The driver compares names
case-sensitively after Unicode NFC normalization. A repeated name reports
``C0017`` with the spelling from the second binding, even when both bindings
point to the same source file.

A missing semicolon
-------------------

Given ``fn<int> answer() = 42 // result``, the compiler reports ``C2013``
and points immediately after ``42``. Write ``42; // result`` to terminate
the function before the comment. The same diagnostic applies when the
file is reached through an import.

Grouped bindings and updates
----------------------------

In ``int a, b, c = 1, 2, "hello";`` the type of ``c`` comes from
``int``. Diagnostic ``C3003`` names ``c`` and labels both the string
and the inherited annotation. Write ``int a, b, string c = 1, 2, "hello";``
to start a new type group at ``c``.

* ``C3057`` means the number of results does not match the targets.
  Count each ``_``. One scalar can supply the entire group.
* ``C3061`` on ``def a, ?b = 1, null;`` means the compiler still needs
  the payload type. Use ``int? b`` or an expression of known nullable type.
* ``C3001`` on ``a, b, a += 1;`` labels both uses of ``a``. If the
  second update should see the first one's result, split the statements.

See `receiving several results
<../../language/statements/Bindings.rst#receiving-several-results>`_
and the `diagnostic label tests
<../../../Compiler/Tests/Frontend/Semantic/diagnostic-output.test>`_.

An argument supplied twice
--------------------------

The following call supplies ``start`` both by position and by name.

.. code-block:: text

   fn take(int start ?: 0, int count) {}
   fn run() = take(1, 2, start = 3);

To see the report from the repository root, run this command with your
built ``cloth`` executable.

.. code-block:: sh

   cloth --src Compiler/Tests/Frontend/Semantic/argument-binding.co

The first line reads ``[C3065] Error: Parameter 'start' is supplied twice``.
The fixture includes a license header, so ``argument-binding.co:4:23``
points to the named argument on line 4. The label ``declared here``
points back to the parameter in ``take``. Give each parameter one value.
For example, this version passes 3 for ``start`` and 2 for ``count``.

.. code-block:: text

   fn take(int start ?: 0, int count) {}
   fn run() = take(count = 2, start = 3);

With a repeated import such as ``using shapes: Point, Point;``, ``C2010``
marks the second ``Point`` and labels the first selection. See the
`import diagnostic <../../../Compiler/Tests/Diagnostics/repeated-import.test>`_.
Use `lexer mode <../Flags.rst#lexer-modes>`_ to inspect the tokens when a
literal or a statement boundary is in doubt. A lexer-only run stops
before parsing the file.

A name missing from a selection
-------------------------------

Here ``fs::Path`` resolves, but the import omits the function called on
line 3. The compiler points to both the call and the selection that
controls which names are available.

.. code-block:: text

   [C3102] Error: The import of 'std::paths' omits 'pathOf'
      ,-[ main.co:3:27 ]
      |
    1 | using fs = std::paths: Path;
      |                        ^^|^
      |                          `--- only 'Path' selected here
      |
    3 | fn<fs::Path> root() = fs::pathOf("routes");
      |                           ^^^|^^
      |                              `---- 'pathOf' is unavailable through 'fs'
      |
      | Help: Change the import to 'using fs = std::paths: Path, pathOf;'.
   ---'

The suggested import keeps ``fs`` and adds only ``pathOf``. If the
selection already renamed the member, the help gives its local name.
When several files could supply the missing name, the compiler leaves
the choice to you. See the `import selection diagnostics
<../../../Compiler/Tests/Diagnostics/import-selections.test>`_.

Failed preconditions
--------------------

Each condition in a `function or method guard
<../../language/expressions/Calls.rst#function-and-method-guards>`_
requires a non-nullable ``bool``. A different type gives ``C3014``.
Cloth reports ``C3156`` for a jump inside the guard or a conflict with
an inherited precondition.

.. code-block:: text

   fn<int> divide(int a, int b) |b != 0| = a / b;
   fn<int> example() = divide(b = 0, a = 84);

Here ``C3157`` marks the zero supplied for ``b`` and labels ``b != 0``
at its declaration. When the condition depends on several arguments,
the diagnostic marks the whole call.

For a list, both ``C3157`` and ``C5001`` identify the failing condition
by its position and highlight that expression. For example, with
``|a > 0, b > 0|`` the call ``divide(84, 0)`` fails precondition 2 of 2.
Writing ``|a > 0 && b > 0|`` gives one precondition with a single label.

When the program discovers the failure at runtime, ``C5001`` names the
function or method. The first label marks the call when its location is
available. The related label marks the condition at its declaration.
For example, in a recursive function each failing call points back to
the expression that invoked that particular call. The program exits
with status 1 before entering the body.

Failed type invariants
----------------------

A `struct or class guard <../../language/types/Declarations.rst#struct-and-class-guards>`_
requires a non-nullable ``bool`` (``C3014``). Cloth reports ``C3158`` for an
invalid type guard, such as a call to a helper or a read of another
object's fields. Use a method precondition for a check that needs to
call user code.

.. code-block:: text

   typedef<struct> Bounds |low >= 0, low <= high| { pub int low, pub int high; }
   fn example() { Bounds b = {8, 3}; }

Here ``C3159`` marks ``{8, 3}`` and labels ``low <= high`` as invariant
2 of 2. For a runtime violation, ``C5002`` names the type whose guard
failed. Each type's list is numbered separately, starting at 1.
The first label marks the construction, write or transition. The
related label points to the invariant, including when an inherited guard
fails. The program exits with status 1.

Both ``C5001`` and ``C5002`` use the same renderer and terminal settings
as compile-time errors. The program embeds the relevant source lines
at build time, so it can show the original code after the source has
changed or moved. See the `runtime diagnostic tests
<../../../Compiler/Tests/Frontend/Driver/guard-diagnostics.test>`_.

Cloth reports ``C3160`` if a field borrow would lose its guarded owner.
For example, to take the address of a field in a struct returned by
value, bind the result to a local first and take the address there.

Object emission and runtime errors
----------------------------------

Source checking reports ``C3029`` on ``void`` in ``1 is void`` because a
`type test <../../language/expressions/Operators.rst>`_ requires a value
type. The same diagnostic appears with ``--emit-object``.

Some errors depend on the target's storage limits. For example, both
dimensions of ``int[0xffffffff][0xffffffff]?`` fit a 32-bit ``usize``,
but the array exceeds even a 64-bit address space. In the `object
emission tests <../../../Compiler/Tests/Frontend/Driver/emit-object-errors.test>`_,
source checking accepts the declaration. Object emission reports
``C4040`` where the program reads the oversized enum field. See
`Emitting and linking object files <Objects.rst>`_.

A runtime error comes from the linked program. In the `division example
<../../../Compiler/Tests/Frontend/Driver/zero-divisor.test>`_, the program prints
``84`` and ``2``, then writes ``Cloth runtime error: integer division by zero``
to standard error and exits with status 1. If the C linker reports an
undefined ``cloth_rt_`` symbol before an executable exists, match the
operation to its `runtime source <Objects.rst#runtime-dependencies>`_.

A nonzero ``std::exit`` call reports ``C5000`` on standard error. The
location points to the call, including when it occurs in an imported
function or a default argument. The executable carries the source excerpt
from compilation. The diagnostic heading includes the requested signed
32-bit status. Compiler and runtime reports use the same terminal settings
for color and source markers. Redirected standard error uses plain text.
See `Ending the process <../../language/expressions/Builtins.rst#ending-the-process>`_.
