.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Operator overloading
====================

A user-defined type can supply an operator for its values. Cloth uses the
applicable overload in preference to the built-in operation. Operators are
private by default. Write ``pub operator`` when callers outside the declaring
type should be able to use one.

.. code-block:: text

   typedef<struct> Position {
       pub int offset;
       pub operator ==(Position other) = offset == other.offset;
       pub operator +(int step) -> Position = { offset + step };
   }

With ``Position p = {2};``, the expression ``p + 3`` produces a new
position whose offset is 5. The original offset stays 2.

The receiver normally appears on the left. A final ``self`` in the parameter
list places it on the right. Operands are required parameters. An exact
match takes precedence over a compatible one, and equally specific matches
are ambiguous. A class may declare ``==(Item)`` for a particular operand
type, ``==(Object)`` for a general operand, or both.

Operand contexts
----------------

An operand context such as ``operator<string> ==()`` supplies a value for
comparison with a string. Cloth first looks for a full binary overload.
Each selected context runs immediately after Cloth evaluates its operand.
For example, if ``view`` declares ``operator<Range<int>> ==()`` and
``bounds`` is a ``Range<int>``, both ``view == bounds`` and ``bounds == view``
call the operator once and compare the two ranges.

An operand context can use ``int<auto>`` or ``float<auto>`` to take
its width from the other operand. Cloth then infers an omitted result
type from the body. The context's result may be wider than the operand.

.. code-block:: text

   typedef<enum> Scale {
       pub One, pub Two;
       pub operator<float<auto>> +() = 1.0 + (1.0 -> float<auto>);
   }

For ``Scale.One + half`` with a ``float<16>`` variable ``half``, the cast
uses 16 bits. The literal on the left of the inner addition gives
the sum 32 bits. With a ``float<64>`` operand, both use 64 bits.
The other operand supplies the width even when this operator runs
inside a generic function with unrelated type parameters.

Evaluation and updates
----------------------

An explicit binary overload evaluates both operands in source order,
including overloads of ``&&``, ``||``, and ``?:``. A dedicated compound
update such as ``+=`` takes precedence over applying the arithmetic
operator and assigning its result. This includes ``**=`` for exponentiation.
Updates return ``void``. In a `grouped update
<../bindings/MultipleAssignment.rst#grouped-updates>`_, each destination resolves
its operator independently.

The `conditional assignments
<../bindings/ConditionalAssignment.rst>`_ ``&&=``, ``||=`` and
``?:=`` have their own short-circuit rules. They cannot be overloaded
and never dispatch to a binary overload.

See `User-defined indexing <../expressions/Indexing.rst#user-defined-indexing>`_
for accessors and bounds checks, `Conversions <../expressions/Conversions.rst>`_
for target selectors and `Equality <Equality.rst>`_ for the built-in comparison
rules.

`Operators <index.rst>`__
