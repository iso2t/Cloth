.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Names available without imports
===============================

The shipped prelude supplies ``Number``, ``Constrained`` and ``Range``.
For example, a function can use a numeric bound and return a range
without a ``using`` declaration.

.. code-block:: text

   fn<Range<T>> through<T: Number>(T first, T last) = first..=last;

See `numeric types <../numeric/index.rst>`__, `ranges <../range/index.rst>`__
and `how names from the prelude are resolved <../../language/names/Imports.rst#standard-library-prelude>`__.
Methods on `strings and characters <../primitive/index.rst>`__ and on
numbers are also available directly on their receivers.

`Standard library <../index.rst>`__
