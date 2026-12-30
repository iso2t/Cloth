.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Ranges
======

A ``Range<T>`` stores ``T start``, ``T end`` and ``bool inclusive``.
The endpoint type must satisfy ``Number``. The prelude supplies the type.
Import ``std::range`` to call the factory.

.. code-block:: text

   using std::range;

   fn<Range<int>> pages(int last) = std::range(1, last, inclusive = true);

``pages(3)`` describes ``1..=3``. Omitting ``inclusive`` or passing
``false`` gives ``1..3``, which excludes 3. Both forms include the start.
A loop reads the bounds once and advances at the endpoint's width.

See `membership <../../language/operators/Membership.rst>`__ and
`iteration <../../language/control-flow/Iteration.rst>`__.

`Standard library <../index.rst>`__
