.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Operator precedence
===================

In ``2 + 3 * 4``, multiplication binds more tightly than addition.
The result is 14. Parentheses change the grouping, so ``(2 + 3) * 4`` gives 20.
Exponentiation groups from the right. ``2 ** 3 ** 2`` means
``2 ** (3 ** 2)``.

Grouping
--------

From weakest to strongest, the binary operators group as follows.

#. ``?:`` (nullable fallback)
#. ``|>`` (`pipeline <../expressions/Pipelines.rst>`_)
#. ``||``
#. ``&&``
#. ``|`` (integer bitwise OR)
#. ``^`` (integer bitwise XOR)
#. ``&`` (integer bitwise AND)
#. ``==``, ``!=``, and ``===``
#. ``<``, ``<=``, ``>``, ``>=``, ``:``, and ``is``
#. ``..`` and ``..=``
#. ``<<`` and ``>>`` (integer shifts)
#. ``->`` (conversion)
#. ``+`` and ``-``
#. ``*``, ``/``, and ``%``
#. ``**``

Fallback and exponentiation associate to the right. A leading numeric
sign applies after exponentiation, so ``-2 ** 2`` gives -4.
``!`` negates a boolean. Parentheses control grouping. For the order
of side effects, see `expression evaluation <../expressions/Evaluation.rst>`__.

Pipelines group from the left. In ``a || b |> check(_) ?: false``,
``check`` receives the result of ``a || b`` and the fallback applies to
the result of ``check``. The braced form ``a || b { |> check(_) } ?: false``
takes the same input. The closing brace ends the last stage, so
``x { |> convert(_) } + 1`` adds one to the result just like
``(x |> convert(_)) + 1``.

The postfix `match expression <../control-flow/Match.rst>`_
binds before binary operators. Write ``(x + y)... { ... }`` to match the
sum. In ``x + y... { ... }`` the subject is ``y``.

For the roles of ``|`` as a guard delimiter and a bitwise operator,
see `Writing conditions <../guards/index.rst#writing-conditions>`_.

`Operators <index.rst>`__
