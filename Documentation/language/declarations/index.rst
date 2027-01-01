.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Type declarations
=================

Use ``typedef`` to give a new type a name. The word in angle brackets tells
Cloth what kind of type you're defining. For an empty class, interface or
struct you can end the declaration with a semicolon. For example,
``typedef<class> Marker;`` and ``typedef<class> Marker {}`` declare the same
empty class.

Choosing a declaration
----------------------

* `Structs <Structs.rst>`__ group fields that are copied together.
* `Enums <Enums.rst>`__ define named constants with optional data.
* `Variants <Variants.rst>`__ carry values supplied when you construct a case.
* `Classes <Classes.rst>`__ give instances an identity and a lifetime.
* `Interfaces <Interfaces.rst>`__ declare operations shared by several types.
* `State declarations <../states/DeclaringStates.rst>`__ attach behavior to a host.

`Language reference <../index.rst>`__
