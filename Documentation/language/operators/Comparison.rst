.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ordering and comparisons
========================

The operators ``<``, ``<=``, ``>`` and ``>=`` compare two operands
and produce a boolean. Integer comparisons use the width and signedness
of the operand type. A literal can take its type from the other operand.

See `Equality <Equality.rst>`_ for ``==``, ``!=`` and ``===``, and
`Ranges and membership <Membership.rst>`_ for comparisons with ranges.

Quantified comparisons
----------------------

Use ``|(...)`` to ask whether **any** comparison succeeds and ``&(...)``
to ask whether **all** succeed. Write the left operand and operator once.

.. code-block:: text

   typedef<enum> Mode { pub Tree, pub Symbols, pub Check, pub Tokens; }

   fn<bool> needsParser(bool ok, Mode mode) =
       ok && mode == |(.Tree, .Symbols, .Check);

   fn<bool> invalid(string kind) = kind != &("library", "executable");
   fn<bool> qualifies(int score, int minimum, int target) =
       score >= &(minimum, target);

For ``==`` and ``!=`` with an enum on the left, a leading dot selects a case
of that enum. Both ``mode == .Tree`` and ``mode == Mode.Tree`` test the same
case. The usual visibility rules apply.

The quantifier joins the results of the individual comparisons. In
particular, ``kind != &(a, b)`` means ``kind != a && kind != b``.
Writing ``kind != |(a, b)`` means ``kind != a || kind != b``, which is
always true for two distinct strings.

Cloth evaluates the left operand once, then visits alternatives from left
to right. Any-of stops at the first true comparison. All-of stops at the
first false comparison. For example, ``next() == |(0, limit())`` calls
``next()`` once and skips ``limit()`` when the result is zero. Each comparison
uses its own ordinary operator resolution. All alternatives must type check,
including ones skipped in a constant initializer.

Quantifiers follow ``==``, ``!=``, ``===``, ``<``, ``<=``, ``>``, ``>=``, ``:``
or ``is``. Each group requires at least two comma-separated alternatives.
The single-operand form ``&(x)`` keeps its address-of meaning.
Groups can nest. For example, ``file is &(Readable, |(Writable, Seekable))``
requires ``Readable`` and at least one of the other two interfaces.
See the `runnable comparisons
<../../../Compiler/Tests/Frontend/Driver/quantified-comparisons.co>`_ for
range, type, and state tests and a trace of evaluation order.

`Operators <index.rst>`__
