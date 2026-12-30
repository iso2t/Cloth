.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Booleans
========

A ``bool`` holds either ``true`` or ``false``. Comparisons return booleans,
so you can combine them to test several conditions at once.

.. code-block:: text

   fn<bool> inBounds(int index, int count) = index >= 0 && index < count;

``inBounds(2, 3)`` returns ``true``. Both ``inBounds(-1, 3)`` and
``inBounds(3, 3)`` return ``false``. The ``&&`` operator skips its
right operand when the left is false.

A nullable boolean has a third possibility, ``null``. In
``flag ?: true``, a present ``false`` stays false. See
`Nullable values <Nullable.rst>`_ and `numeric conversions
<../expressions/Conversions.rst>`_.

`Types <index.rst>`__
