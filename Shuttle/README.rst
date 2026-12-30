.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Building Cloth projects with Shuttle
====================================

Use ``shuttle init`` to start a Cloth project and ``shuttle run`` to build and
run it. Shuttle reads the KDL v2 manifest in ``build.k`` and invokes the
Cloth compiler. Use ``shuttle build`` to build a single target and print its
artifact path.

A first executable
------------------

From the Cloth checkout, build the compiler and runtime with ``make`` or
``mingw32-make`` and build Shuttle with
``cargo build --release --locked --manifest-path Shuttle/Cargo.toml``.
Put ``shuttle`` and ``cloth`` on your path or pass the compiler path with
``--compiler``.

.. code-block:: sh

   shuttle init hello
   cd hello
   shuttle run

The program prints ``Hello, world!``.
With no path argument, ``shuttle init`` initializes the current directory.
The directory name supplies the project name. Shuttle creates ``src/main.co``
and the following ``build.k``. If either file already exists, initialization
stops and preserves the existing files.

.. code-block:: text

   project "hello" version="0.1.0" {
       target "executable" entry="src/main.co"
   }

A standalone library can use the same layout. Give the library target
``entry="src/api.co"`` and the kind ``"library"``. Its import name
defaults to the project name. Set ``module="Arithmetic"`` to supply another
Cloth identifier, for example when the project name contains a hyphen.

Run a project
-------------

Shuttle looks for ``build.k`` in the given directory and its parents.
With no path, it starts in the current directory. You can also pass the
manifest file directly. Arguments after ``--`` go directly to the program.
For example, from the Cloth checkout the calculator prints ``42``.

.. code-block:: sh

   shuttle run examples/calculator -- 6 '*' 7

Shuttle builds every declared executable and library and compiles each
included module with an ``api``, including unused APIs. A module that owns
a target's entry file builds with that target. Each executable links its own
``uses`` dependencies. All compilation and linking must succeed before the
program starts.

Shuttle runs the executable that inherits the project name, or the sole
executable when there is only one. To choose among several named executables,
use ``shuttle run --target NAME``. The program starts in the project directory
and inherits standard input, output, and error.
When ``main`` returns or the program calls ``std::exit``, Shuttle writes
``Process finished with exit code: <code>`` to standard error and returns
the same code to its caller. On POSIX, the OS exposes the low eight bits,
so ``std::exit(263)`` gives Shuttle exit code 7.
``run`` accepts the same manifest and toolchain options as ``build``.

Add a module to a project
-------------------------

Run this command from the project directory or one of its subdirectories.

.. code-block:: sh

   shuttle init --module Arithmetic

Shuttle finds the nearest ``build.k`` and adds ``include "Arithmetic"``.
The new ``Arithmetic/`` directory at the project root contains ``module.k``
and ``src/api.co``. Module names must be available in the project and follow
Cloth's identifier rules. ``init --module``, ``build.k`` and ``module.k`` all
reject reserved keywords such as ``fn`` and the lone underscore ``_``.

Concurrent module additions take turns updating ``build.k``. Shuttle keeps
``.shuttle.lock`` in the project root and holds an operating-system lock
on it during each update. If an addition is interrupted before its include
is published, rerun ``shuttle init --module NAME`` to finish registering it.

The generated API exports ``answer()``. To call it from the executable,
add a ``uses`` declaration to its target in ``build.k``.

.. code-block:: text

   target "executable" entry="src/main.co" {
       uses "Arithmetic"
   }

Use the exported function in ``src/main.co``, then run ``shuttle run``.
The command returns exit status 42.

.. code-block:: text

   using Arithmetic : answer;
   pub fn<int> main() = answer();

Build an executable and a library
---------------------------------

The `calculator example <../examples/calculator>`_ includes two sibling
module directories in its ``build.k``. Each directory has a ``module.k``
beside its ``src/``. Project paths are relative to ``build.k``. A module's
API path is relative to its ``module.k``.

.. code-block:: text

   project "calculator" version="0.1.0" {
       include "Console"
       include "Arithmetic"

       target "executable" entry="Console/src/main.co"
       target "library" name="arithmetic-lib" module="Arithmetic"
   }

Declare the dependency in ``Console/module.k``.

.. code-block:: text

   module "Console" {
       uses "Arithmetic"
   }

Give ``Arithmetic/module.k`` the import name and public source file.

.. code-block:: text

   module "Arithmetic" api="src/api.co"

The `console entry <../examples/calculator/Console/src/main.co>`_ imports
``add``, ``subtract``, ``multiply``, and ``divide`` from the
`Arithmetic API <../examples/calculator/Arithmetic/src/api.co>`_.
Shuttle builds the modules reached through ``uses``. To use a module from
a project-owned entry such as ``src/main.co``, put ``uses`` inside that
``target`` node.

From the Cloth checkout, build either target from the console module's
source directory.

.. code-block:: sh

   cd examples/calculator/Console/src
   shuttle build
   shuttle build arithmetic-lib

The first build produces the ``calculator`` executable. Run the path it
prints with ``6 '*' 7`` to get ``42``. The console accepts two signed
32-bit integers and one of ``+``, ``-``, ``*``, or ``/``. Division truncates
toward zero. The second build produces ``arithmetic-lib.o`` for other
Cloth projects to link.

``shuttle build`` searches the current directory and its parents for the
nearest ``build.k``. It selects the target that inherits the project name.
When every target has an explicit name, a sole target is the default.
With several named targets, Shuttle lists the choices. To select a project
explicitly, pass ``--manifest-path PATH`` with a manifest file or a directory
containing ``build.k``.

The default output is ``build/<target-triple>/<artifact>``. A project can
add ``output "out"`` to choose another directory. For a single build,
``shuttle build --output-dir DIR`` overrides that setting and prints the path
to ``DIR/<target-triple>/<artifact>``. Relative paths start at the current
working directory. Prebuilt dependencies keep their own output locations.
Use a separate directory for each concurrent build whose result you need
to keep.

Shuttle finishes compilation and linking before publishing the selected
targets. If publication fails, Shuttle restores the previous executables
and library objects and removes any outputs the failed build added. If the
filesystem prevents a restore, Shuttle reports the affected path and keeps
the backups for recovery.
Concurrent builds use ``.shuttle.lock`` in the output directory to publish
one at a time. If a process stops during publication, the next Shuttle
build or prebuilt reader for that target restores the previous set before
using it.

C sources and headers
---------------------

A target or included module that owns a C binding can declare its C
inputs. Paths resolve from the ``build.k`` or ``module.k`` that declares
them. For example, this target builds ``vendor/add.c`` and makes
``vendor/include/add.h`` available as ``#include "add.h"``.

.. code-block:: text

   project "answer" {
       target "executable" entry="src/main.co" {
           native "c" {
               include-dir "vendor/include"
               source "vendor/add.c"
           }
       }
   }

``shuttle run`` builds and runs the target. Each source is compiled once
for its owner. A prebuilt consumer needs the provider's Cloth API and
object. The provider's C headers, sources and Clang are needed when
rebuilding that provider. See the `Cloth binding example
<../Documentation/compiler/driver/Objects.rst#calling-c-functions>`_.

Import a C header as a Cloth module
-----------------------------------

Add ``bindings`` to a target's or included module's ``native "c"`` block.
For example, this ``build.k`` publishes a library named ``MeterRaw``
directly from ``vendor headers/meter.h``.

.. code-block:: text

   project "meter" {
       target "library" module="MeterRaw" {
           native "c" {
               include-dir "vendor headers"
               bindings "MeterRaw" header="meter.h" {
                   select "meter_status"
                   select "METER_COUNT" as="count"
               }
           }
       }
   }

Given the following header, a consumer that declares ``uses "MeterRaw"``
can call the generated functions with an ordinary Cloth import.

.. code-block:: c

   #include <stddef.h>
   typedef size_t meter_size;
   #define METER_COUNT ((meter_size)2)
   static inline int meter_status(meter_size n) { return (int)(40 + n); }

.. code-block:: text

   using MeterRaw: meter_status, count;
   pub fn<int> main() = meter_status(count()) -> int;

``shuttle run`` in the consumer returns 42. For a function defined outside
the header, declare its companion ``source`` or ``archive`` in the provider.
To use a generated module privately, give it a name of its own and import
it from the target's handwritten Cloth sources.

Each ``select`` names a C declaration in the header or its includes.
``as`` gives it a Cloth name, including when the C name is a Cloth keyword.
With no selections, Shuttle considers declarations written in the named
header. It reads transitive includes to resolve types. Functions need a
fixed C prototype using the supported scalar types or declared byte buffers. Typedefs are resolved
in signatures, including aliases of ``size_t``. Scalar object-like macros
and C enumerators become typed, zero-argument functions. Shuttle reports
skipped declarations at the header location. Selecting an unsupported item
fails the build. Wrap a function-like macro in a handwritten C body when
its argument evaluation needs C semantics.

To bind a C function that consumes bytes synchronously, name its pointer
and count in the selection. For example, for ``meter_checksum(const unsigned
char *data, size_t length, unsigned int seed)``, use the following selection
inside the header's ``bindings`` block.

.. code-block:: text

   select "meter_checksum" as="checksum" {
       borrow "data" count="length"
   }

Cloth callers write ``checksum(bytes, 2)``. Shuttle emits a single
``final unsigned int<8>[] data`` parameter for the adjacent C pointer and
count, followed by ``seed``. The pointer must point to read-only bytes, and
the count must match the target's ``size_t``. Repeat ``borrow`` for a second
pair in the same function. Each declaration promises that C accepts
``(NULL, 0)`` for empty input and finishes using the bytes within the call.
Check the vendor's contract before making that promise. See
`Passing a read-only byte buffer
<../Documentation/compiler/driver/Objects.rst#passing-a-read-only-byte-buffer>`_.

Generation uses the provider's ``CLOTH_CLANG``, target and ordered include
directories. Install the matching libclang shared library. If several LLVM
installations are present, set ``LIBCLANG_PATH`` to the directory containing
its ``libclang.dll`` or ``libclang.so``. Shuttle reads the headers again on
each source build and publishes the generated source alongside the target
as ``<target>.<module>.co``. For a prebuilt MeterRaw provider, distribute
``meter.MeterRaw.co`` with ``meter.o`` in the provider's target-triple
directory. A consumer can then check the published API and run without the
private headers, Clang or libclang.

Link a static C library
-----------------------

Declare a vendor archive in the target or module that calls it. For
example, if ``meter.h`` declares ``int reading(void);`` and ``libmeter.a``
defines the function, the provider can use this ``Meter/module.k``.

.. code-block:: text

   module "Meter" api="src/api.co" {
       native "c" {
           include-dir "vendor/include"
           archive "vendor/libmeter.a"
       }
   }

In ``Meter/src/api.co``, expose the function under its Cloth name.

.. code-block:: text

   interop<C> {
       #include "meter.h"
   }
   pub fn<int> reading() = interop<C>("reading");

An executable or another library declares ``uses "Meter"``. Shuttle follows
the dependency chain to the final link. It passes every Cloth object
first, then the executable's archives, then each provider's archives
before those of its dependencies. Within one owner, target entries come
before included-module entries. List archives in linker order. If ``liba.a``
calls into ``libb.a``, list ``liba.a`` first. An archive can be repeated
when a circular native dependency requires a second pass.

Use a regular static archive of relocatable native objects for the
selected target. For example, from the vendor directory run
``cc -c meter.c -o meter.o`` and ``ar rcs libmeter.a meter.o`` with
the target toolchain. Shuttle checks the members' object format and
architecture and stages the checked bytes for the linker. A missing
archive or incompatible member identifies the owner and archive path.

To distribute Meter prebuilt, ship its manifests, Cloth API and imported
Cloth sources, the target-specific library object, and the vendor archive
at the path declared in ``module.k``. Paths are relative to the manifest
that declares them. Keep generic Cloth bodies available for specialization
in the consumer. Put C access used by a public generic behind an exported
concrete function so each specialization calls into the provider object.
The provider needs its private C headers and companion sources when it
rebuilds that object.

Use a library from another project
----------------------------------

Declare the provider in the consumer's ``build.k`` and refer to its import
name from the target or module that uses it.

.. code-block:: text

   project "consumer" {
       dependency "Arithmetic" path="../calculator"
       target "executable" entry="src/main.co" {
           uses "Arithmetic"
       }
   }

Shuttle selects the provider's library target by its Cloth module name.
The path can point to the project directory or its ``build.k``. Each
reachable source library compiles once per executable build. For an
existing object, build its named target for the same machine width and
add ``prebuilt=#true`` to the ``dependency`` node. Keep its manifest,
API source and imports beside the artifact for type checking and generic
specialization. Check `runtime compatibility
<../Documentation/compiler/driver/Objects.rst#runtime-compatibility>`_
before reusing objects from an older compiler.

Before linking a prebuilt, Shuttle checks the native interfaces recorded in
the object against the source checked for this executable. For example,
swapping two ``int`` parameter names changes how a named call passes its
arguments and requires a provider rebuild. Swapping two ``int`` fields in
a returned struct also requires a rebuild because a consumer reads each
field at its checked byte offset. A function that returns a borrowed
pointer records which parameter supplied it. Switching the return from
one pointer parameter to another requires a rebuild even when their
types and names stay the same. If an interface has changed or an older
object lacks a record, rebuild the library target named in the diagnostic
for the same target width. See `Native libraries <../Documentation/compiler/driver/Objects.rst#native-libraries>`_.

Check the shipped standard library
----------------------------------

Building the shipped `standard library project <../Compiler/Stdlib/build.k>`_ is a
smoke check. Its `entry file <../Compiler/Stdlib/StandardLibrary/src/Library.co>`_
imports every shipped `standard library component <../Compiler/Stdlib/README.rst>`_.
The resulting ``Cloth-Standard-Library.o`` exports no public symbols.
Run the check from the repository root.

.. code-block:: sh

   cargo run --locked --manifest-path Shuttle/Cargo.toml -- build --manifest-path Compiler/Stdlib/build.k --compiler build/cloth --stdlib Compiler/Stdlib/StandardLibrary/src

Applications can write ``using std::console;`` and call ``std::println("ready")``,
or select individual names with imports such as ``using std::console: println;``.
Shuttle links each executable
with the selected target's ``libcloth_runtime.a``, which supplies native
helpers such as the console writer. See the
`console example <../Compiler/Tests/Frontend/Driver/Inputs/println.co>`_.

Target and tool selection
-------------------------

``--target-bits 32`` or ``--target-bits 64`` selects an x86 width.
Shuttle queries ``cloth --print-target`` at that width and links
``lib/cloth/<target>/libcloth_runtime.a`` beside the compiler. A missing
archive reports the requested triple and the path searched. Build a
second runtime with ``make runtime RUNTIME_TARGET_BITS=32`` or the
corresponding MinGW Make command. The C toolchain must supply libraries
for that width. On i686 Linux, conversions between floats and integers
wider than 64 bits can require 128-bit compiler builtins that the system
``libgcc`` omits. Use a linker driver with those builtins, or a ``--cc``
wrapper that links a matching compiler runtime. Set ``RUNTIME_CC`` and
``RUNTIME_AR`` to choose the compiler and archiver that build the archive.

Build options take precedence over the corresponding environment variables.

A compiler project can declare one ``bootstrap-seed`` in its root
``build.k``, as in the `compiler manifest <../Compiler/build.k>`_.
Both ``build`` and ``run`` execute that file as the compiler for the entire
build. The path is relative to the manifest and must resolve inside
the project. A dependency's seed has no effect. Use a trusted seed and
keep it separate from the target outputs. If the seed is missing,
`install it <../Compiler/README.rst#install-the-first-seed>`_ or pass
``--compiler PATH`` to select another compiler.

.. list-table::
   :header-rows: 1

   * - Option
     - Environment
     - Value
   * - ``--compiler``
     - ``CLOTHC``
     - Overrides the project's bootstrap seed. Projects without a seed default to ``cloth`` on ``PATH`` or beside Shuttle.
   * - ``--cc``
     - ``CC``
     - GCC-compatible C linker driver for the target. Defaults to ``gcc`` on Windows and ``cc`` elsewhere.
   * - ``--runtime-dir``
     - ``CLOTH_RUNTIME_DIR``
     - Directory containing the per-triple runtime directories.
   * - ``--stdlib``
     - ``CLOTH_STDLIB``
     - Override the standard library bundled with the selected compiler.
