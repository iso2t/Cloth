.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Logical operators
=================

The operator ``!`` negates a boolean. The built-in operators ``&&``
and ``||`` evaluate their left operand first.

* In ``a && b``, if ``a`` is false, the result is false and Cloth skips
  ``b``.
* In ``a || b``, if ``a`` is true, the result is true and Cloth skips ``b``.

For instance, ``n != 0 && 100 / n > 1`` never divides by zero. A skipped
operand has no effects. This includes any block that computes its value.

An `overloaded operator <Overloading.rst>`_ evaluates both operands.
The `conditional assignments <../bindings/ConditionalAssignment.rst>`_
``&&=`` and ``||=`` have their own rules for skipping a write.

`Operators <index.rst>`__
