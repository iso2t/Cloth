.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Nullable values
===============

Import ``std::values`` to work with values of type ``T?``. Use
``isPresent<T>(T? value)`` to test whether the value is non-null.

.. code-block:: text

   using std::values;

   fn<int> port(int? setting, int? fallback) {
       int? chosen = std::firstPresent<int>(std::nullIf<int>(setting, 0), fallback);
       return std::unwrapOr<int>(chosen, 8080);
   }

The program treats a zero in ``setting`` as unspecified. The call
``port(0, 443)`` therefore returns 443. If both inputs are absent, the result
is 8080. A zero in ``fallback`` is still a value, so ``port(null, 0)`` returns
0.

``nullIf<T>(T? value, T sentinel)``
   Return ``null`` for a value equal to ``sentinel``. Otherwise return the
   original nullable value. The type must support equality.
``firstPresent<T>(T?... values)``
   Return the first non-null argument in order, or ``null`` when there
   is none. Both functions return ``T?``.
``unwrap<T>(T? wrapper)``
   Return the contained ``T``. Passing ``null`` violates the
   `precondition <../../language/guards/Preconditions.rst>`__.
``unwrapOr<T>(T? wrapper, T fallback)``
   Return the contained ``T`` or the fallback. Function arguments are
   evaluated before the call. Use the `fallback operator <../../language/types/Nullable.rst>`__
   if computing the alternative should depend on the first value.

`Standard library <../index.rst>`__
