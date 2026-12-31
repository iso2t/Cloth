.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Cloth language reference
========================

Look up a `keyword <lexical/Keywords.rst>`_ such as ``def``, a `symbol
<Symbols.rst>`_ such as ``?:``, or a `term <Glossary.rst>`_ such as *owner*.
For a first introduction to programming in Cloth, start with `the guide
<../guide/index.rst>`__.

.. _names-and-functions:

Source files and functions
--------------------------

* `Source text <lexical/index.rst>`__ — File structure, identifiers,
  comments and literals.
* `Names and visibility <names/index.rst>`__ — Namespaces, imports and
  access to declarations.
* `Functions <functions/index.rst>`__ — Declarations, arguments, defaults
  and results. See `Overload resolution <functions/Overloading.rst>`__ for
  calls that match several declarations.
* `Native interoperability <interop/index.rst>`__ — Calling C functions,
  defining assembly functions and binding registers in inline assembly.

Types
-----

* `Types <types/index.rst>`__ — Numbers, text, nullable values, references,
  pointers and inference.
* `Type declarations <declarations/index.rst>`__ — Structs, enums, classes
  and interfaces.
* `Arrays <arrays/index.rst>`__ — Dimensions, indexing, copying and
  borrowing.
* `Generics <generics/index.rst>`__ — Type parameters, inference and bounds.

Objects
-------

* `Objects <objects/index.rst>`__ — Constructors, fields, methods and
  dispatch.
* `Ownership <ownership/index.rst>`__ — When objects are destroyed and how
  long aliases remain valid.
* `Named states <states/index.rst>`__ — Entering and leaving states,
  carrying data and calling state methods.

Expressions and statements
--------------------------

* `Bindings and assignment <bindings/index.rst>`__ — Declaring variables and
  updating stored values.
* `Expressions <expressions/index.rst>`__ — Evaluation order, member access,
  conversions, interpolation and pipelines.
* `Operators <operators/index.rst>`__ — Precedence, arithmetic, ranges, bit
  slices and equality.
* `Control flow <control-flow/index.rst>`__ — Conditionals, matches, loops
  and jumps.
* `Guards <guards/index.rst>`__ — Preconditions, invariants, constraints and
  conditional operations.

For limits on what the compiler can generate for a particular target, see
`native code support <../compiler/driver/Support.rst>`__.

`Cloth documentation <../index.rst>`__
