.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Fixed-size arrays
=================

In ``int[3]``, the number in brackets fixes the length of the array. This
length is the *extent* of the dimension. Each additional pair of brackets
adds a dimension. The number of dimensions is the *rank*.

Use an integer literal or a visible integer constant for the extent. After
``const usize COLS = 3;``, ``int[COLS]`` and ``int[3]`` are the same type.
The constant can belong to a file, namespace or type and can be declared
later. Its value must fit in ``usize`` on the target. Zero is valid.

.. code-block:: text

   fn<int> last() {
       int[3] counts = [4, 8, 12];
       return counts[2];
   }

The last index of ``counts`` is 2, so ``last()`` returns 12. The extent is
part of the declared type. An initializer must supply exactly three
elements. See `Copying <Copying.rst>`_ for how assignment affects them.

Use ``values::size`` to read the length of the outer dimension. Empty brackets
leave that length unspecified. A mutable `growable array <Growable.rst>`__
such as ``int[]`` can change length. A `variadic parameter
<../functions/Variadics.rst>`__ written ``T... name`` receives a ``T[]``
array.

`Arrays <index.rst>`__
