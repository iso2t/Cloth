.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Bindings and assignment
=======================

A binding introduces a name. An assignment replaces the value in an
existing location. For example, ``int count = 1;`` introduces ``count``,
and ``count += 2;`` changes its value to ``3``.

Declaring names
---------------

* `Local variables and immutable bindings <Variables.rst>`__
* `File and type constants <Constants.rst>`__
* `Computing a value on each read <DeferredBindings.rst>`__
* `Borrowing a storage location <../types/References.rst>`__
* `Constraining a numeric binding <../guards/Constraints.rst>`__

Writing values
--------------

* `Assignment and compound updates <Assignment.rst>`__
* `Several destinations and grouped updates <MultipleAssignment.rst>`__
* `Short-circuit assignment <ConditionalAssignment.rst>`__
* `Guarding a write <../guards/Assignments.rst>`__

`Language reference <../index.rst>`__
