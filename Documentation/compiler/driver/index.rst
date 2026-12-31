.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Compiler driver
===============

The driver checks a source file and its imports. It can also emit
a relocatable object, assembly or LLVM IR. A platform linker combines
objects and libraries into an executable.

Check a program
---------------

* `Flags and defaults <../Flags.rst>`__
* `Inspect tokens, declarations and syntax trees <Inspection.rst>`__
* `Read a diagnostic <Diagnostics.rst>`__
* `Declare main and receive command-line arguments <EntryPoint.rst>`__

Build a program
---------------

* `Write object files, assembly and LLVM IR <Output.rst>`__
* `Link an executable and select its runtime <Linking.rst>`__
* `Compile a library and its client separately <Libraries.rst>`__
* `Compile and link C code <C.rst>`__
* `Check and emit assembly blocks <Assembly.rst>`__

Native code support
-------------------

* `Function calls, local values and class instances <Support.rst>`__
* `Arrays, ranges and loops <Arrays.rst>`__
* `Runtime compatibility <Linking.rst#runtime-compatibility>`__

`Compiler manual <../index.rst>`__
