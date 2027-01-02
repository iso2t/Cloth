.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Compiler flags
==============

Run ``cloth --src PATH`` to check a source file. A successful check prints
nothing and returns 0. A compilation error goes to standard error and
returns 1. A bare path such as ``cloth main.co`` prints tokens. Use
``--src`` for a full check.

``cloth --help`` lists the supported options and their arguments.
``cloth --version`` prints ``Cloth Compiler v0.1.10``.
Both commands write to standard output and return 0 without requiring
a source file.

Source files and imports
------------------------

The ``--src PATH`` option selects a UTF-8 ``.co`` or ``.clib`` entry file.
Quote paths that contain spaces. An empty filename stem or the single-dot stem
in ``..co`` produces ``C0012``. A name such as ``.hidden.part.CLIB`` has the
valid stem ``.hidden.part``.

A compile or lexer-only request with no input file produces ``C0017`` and
leaves standard output empty. A trailing ``--src`` without a path produces
``C0002``.

The compiler follows ``using`` imports from the entry file. The entry and
all imported modules use the same grammar.
Terminate each import and simple statement with ``;``. See `Source files
and literals <../language/lexical/SourceFiles.rst#statement-boundaries>`_
for statement boundaries and `Namespaces and imports
<../language/names/index.rst>`_ for import selection.

Ordinary file imports search the entry directory first, then the standard
library. Component imports such as ``using std::math;`` search the selected
standard library root.
By default, Cloth finds the library in ``lib/cloth/stdlib`` relative to
the compiler executable. Use ``--stdlib PATH`` to select the directory
containing ``std/console.co`` and ``std/collections.co``, such as
``Compiler/Stdlib/StandardLibrary/src`` in the checkout. The selected library also supplies the
declaration for `collection iteration
<../language/control-flow/Iteration.rst#collection-iteration>`_.

Use ``cloth --print-ownership --src file.co`` to inspect the checked
ownership requirements, result sources and effects of callables declared
in a file. See `inspecting ownership <driver/Inspection.rst#inspect-ownership>`__.

Lexer modes
-----------

Both lexer modes stop after scanning the source. For syntax trees,
symbols, ``--check`` and the other developer options omitted from ``--help``,
see `inspecting a source file <driver/Inspection.rst>`__.

.. list-table::
   :header-rows: 1

   * - Option
     - Output on success
     - Driver return code
   * - ``-l``
     - No output
     - ``0xD00001``
   * - ``-L``
     - Token table on standard output
     - ``0xD00002``

Unix shells expose the low eight bits of these codes, 1 and 2
respectively.

Use ``-L`` to check operator boundaries. The lexer prints ``**=``,
``&&=``, ``||=`` and ``?:=`` as single tokens. A space before the
equals sign splits each into two tokens. In ``found||=search()|ready|;``
the table shows ``OR_EQUAL`` followed by the call and two separate
``PIPE`` tokens around the guard. See the `operator token example
<../../Compiler/Tests/Frontend/Lexer/assignment-operators.co>`_.

Program kind
------------

``--kind library`` checks declarations and bodies. This is the default.
A file containing only helper functions is a valid library.

``--kind executable`` also requires exactly one top-level ``main`` in the
entry file. It can take no parameters or one ``string[]`` or ``string[]?``
parameter. Its return type can be ``void``, ``isize``, or a signed ``int``
at a supported width. For the signature used in native object files,
see `Entry point and output <driver/EntryPoint.rst>`_.

Target width
------------

``--target-bits 32`` and ``--target-bits 64`` select the width for
``isize``, ``usize``, and `array extents
<../language/arrays/Multidimensional.rst>`_. The default is the
native pointer width.

On x86, the toolchain supports both widths. On ARM64, ``--target-bits 32``
works for type checking pure Cloth code. With that option on ARM64,
the driver reports ``C4000`` and exits with status 1 if you query the target,
emit code, or compile C inputs. A failed target query leaves standard output
empty.

``--print-target`` writes LLVM's canonical target triple to standard output and exits
with status 0. Use ``--target-bits`` to query a supported width. If the
command also selects a source (``--src``), output (``--emit``, ``-o``,
``--output``, or ``--emit-object``), or a lexer mode (``-l`` or ``-L``),
the driver names the conflicting option in a ``C0017`` diagnostic on
standard error and exits with status 1.

.. _object-emission:

Native output
-------------

Use ``--emit object`` for a relocatable object file, ``--emit assembly`` for
target assembly and ``--emit llvm-ir`` for the verified module as textual LLVM
IR. In a command with ``--src PATH``, select ``--kind executable`` or give the
library a ``--module-name NAME``. Lexer modes stop before code generation.

By default, Cloth replaces the source file's extension with ``.o``, ``.s``,
or ``.ll`` in the same directory. For example, ``--emit llvm-ir`` on
``src/main.co`` writes ``src/main.ll``. Use ``-o PATH`` or ``--output PATH``
to choose the full output path, including its extension.

An output path alone selects the default object format. The legacy
spelling ``--emit-object PATH`` is an alias for ``-o PATH``. With no
emission or output option, the driver checks the source. For compile
and link commands, see `Emitting object files, assembly, and LLVM IR <driver/index.rst>`_.

Linking modules and C sources
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Use ``--extern NAME=SOURCE`` to bind a separately built library. With
``--record-extern-interfaces``, the compiler checks every ``--extern`` source
and records its native interface in the output. Shuttle uses this option when
linking a prebuilt library. See `Native libraries <driver/Libraries.rst>`_.

Use ``--source-module NAME=SOURCE`` for a Cloth source file compiled with the
current target. For an external library, ``--source-module OWNER.NAME=SOURCE``
makes that import available to the sources of the corresponding
``--extern OWNER=API``.

For example, ``--source-module Meter.Raw=generated/meter.co`` lets Meter's
sources write ``using Raw: status;``. Two libraries can each have a private
``Raw``. A matching ordinary module in the same import scope produces an
ambiguity diagnostic. Shuttle supplies these options for generated headers.

With ``--src``, use ``--c-include DIR`` to add a C header search directory
and ``--c-source FILE`` to compile a companion C source. Both options can
be repeated. Paths on the command line are relative to the working
directory. Source checking invokes Clang for C inputs. Native emission
also links their bitcode. See `Calling C functions <driver/C.rst>`_.

For ``interop<ASM>``, the driver checks instructions with Clang's
integrated assembler during source checking and emission. See
`Checking and emitting assembly <driver/Assembly.rst>`_.

.. _native-values-and-operations:

For the behavior of values in source, see the `language reference
<../language/index.rst>`_. For byte sizes and field offsets, see
`Aggregate storage layout <storage/Aggregates.rst>`_.

`Compiler manual <index.rst>`__
