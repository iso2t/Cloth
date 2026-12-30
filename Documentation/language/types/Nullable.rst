.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Nullable values
===============

Append ``?`` to a type to allow ``null``. For example, an ``int?`` can hold
any ``int`` or be absent. Only ``null`` means absent. Values such as ``0``,
``false``, ``0.0`` and ``'\0'`` are present. So are the first case of an enum
and a struct whose fields are all zero.

An empty range is also a present value. With ``Range<int>? bounds = 13..13``,
``bounds != null`` is true even though a loop over those bounds visits no
integers. Assigning ``null`` makes the range absent.

Testing for absence
-------------------

Test ``value == null`` to check for absence. The two `guarded return
<../guards/Jumps.rst>`_ statements below test the same variable before and
after assigning ``null``.

.. code-block:: text

   pub fn<int> main() {
       int? value = 0;
       return 1 |value == null || value != 0|;
       value = null;
       return 2 |value != null|;
       return 42;
   }

At first ``value`` holds zero, so both parts of the first guard are false.
After the assignment ``value`` is absent, so the second guard is also false.
The program reaches ``return 42;``.

Fallback values
---------------

For a nullable value, ``value ?: fallback`` gives the contained value if it’s
present. Only when ``value`` is ``null`` does Cloth evaluate ``fallback``. For
example, ``port ?: 8080`` keeps port 0, and ``flag ?: true`` keeps ``false``.

Use a `match <../control-flow/Match.rst>`_ when each possibility needs
different handling. For example, the `directory query
<../../stdlib/paths/index.rst>`_ distinguishes ``true``, ``false`` and
``null``.

Use `guarded member access <../expressions/MemberAccess.rst>`__ to call a
method only when its receiver is present. In an array type, the `position of
the question mark <../arrays/Multidimensional.rst>`__ determines whether the
array or its elements can be absent. See `Evaluation and updates
<../expressions/Evaluation.rst#evaluation-and-updates>`_ for evaluation
order.

The same spelling in a `parameter declaration
<../functions/Parameters.rst#omission-and-null>`_ supplies a default
when an argument is omitted.

`Types <index.rst>`__
