.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Parameters
==========

A parameter names a value or storage location that the function can use.
Write the type before the parameter name. Separate parameters with commas.

.. code-block:: text

   fn<int> shift(int value, int amount ?: 1) = value + amount;

Default values
--------------

A parameter may have a default value. Write ``?:`` after its name,
followed by the default expression. Cloth uses the default only when the
caller omits the argument. ``shift(4)`` returns ``5`` and ``shift(4, 3)``
returns ``7``.

A default can read earlier parameters. Names in the expression are
resolved where the function is declared.

.. code-block:: text

   fn<int> span(int first, int last ?: first + 2) = last - first;

In ``span(40)``, the default gives ``last`` the value ``42``, so the
result is ``2``. In ``span(40, 49)``, the default never runs. See
`Argument evaluation order <Arguments.rst#evaluation-order>`_.

Omission and null
-----------------

Omitting a nullable argument and passing ``null`` have different effects. In
this example the first ``?:`` declares a default. The second checks the value
that reached the function.

.. code-block:: text

   fn<int> amount(int? value ?: 7) = value ?: 0;

* ``amount()`` returns ``7``. The parameter takes its default.
* ``amount(null)`` returns ``0``. The parameter receives ``null``, so the
  `fallback expression <../types/Nullable.rst>`_ supplies ``0``.
* ``amount(3)`` returns ``3``. Neither default nor fallback runs.

Read-only parameters
--------------------

Write ``final int n`` to prevent reassignment of ``n``. With ``int n``, the
function can change its own copy without changing the caller’s variable. To
update the caller’s variable, use a `reference parameter
<../types/References.rst>`_. For class instances and aggregate values, see
`Passing ownership <../ownership/Parameters.rst>`_.

`Functions <index.rst>`__
