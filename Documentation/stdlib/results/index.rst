.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Results
========

Import ``std::results`` when a caller can recover from failure. The
`variant <../../language/declarations/Variants.rst>`__ ``std::Result<T, E>``
has two cases. ``Ok(T value)`` carries a successful value and ``Err(E error)``
describes what went wrong. Construct one of the cases explicitly.

Handling both outcomes
----------------------

Match the result to decide what to do in each case. Here ``main`` prints
``21``. Passing zero to ``divide`` would print ``DivisionByZero``.

.. code-block:: text

   using std::console;
   using std::results;

   typedef<enum> MathError { pub DivisionByZero; }

   fn<std::Result<int, MathError>> divide(int a, int b) {
       return .Err(MathError.DivisionByZero) |b == 0|;
       return .Ok(a / b);
   }

   pub fn main() {
       divide(42, 2)... {
           when .Ok(value) = std::println(value);
           when .Err(error) = std::println(error::name);
       }
   }

Use a `guard <../../language/guards/index.rst>`__ for a condition the caller
must satisfy. Use a result when the caller can choose how to handle an
outcome, such as a failed `file read <../files/index.rst>`__.

Propagating an error
--------------------

``std::try(expr)`` evaluates ``expr`` once. On success it produces the value
inside ``Ok``. On failure it immediately returns ``.Err(error)`` from the
current function or method. Here a missing name is a successful lookup.
An unavailable directory prevents the test for ``null`` from running.

.. code-block:: text

   using std::results;

   typedef<enum> LookupError { pub Unavailable; }

   fn<std::Result<string?, LookupError>> lookup(int id) {
       return .Err(LookupError.Unavailable) |id < 0|;
       return .Ok(null) |id == 0|;
       return .Ok("Ada");
   }

   fn<std::Result<bool, LookupError>> exists(int id) {
       def name := std::try(lookup(id));
       return .Ok(name != null);
   }

The success type changes from ``string?`` to ``bool``. The error type must
match exactly. To translate an error, match the result and construct the
new error in the ``Err`` arm. See `return values
<../../language/functions/ReturnValues.rst>`__ for where propagation is allowed.

Success without data
--------------------

Use the empty struct ``std::Unit`` when success needs no payload beyond
the case itself. Construct it with ``.Ok({})``. Calling ``std::try`` on
such a result as a statement handles the error and leaves a ``Unit``.

.. code-block:: text

   using std::results;

   typedef<enum> AccessError { pub Denied; }

   fn<std::Result<std::Unit, AccessError>> check(bool allowed) {
       return .Err(AccessError.Denied) |!allowed|;
       return .Ok({});
   }

   fn<std::Result<int, AccessError>> answer(bool allowed) {
       std::try(check(allowed));
       return .Ok(42);
   }

Discarding a result
-------------------

Cloth reports ``C3167`` when a statement such as ``check(false);`` drops a
result. The rule also applies to ``file?.readResult();`` because the read
can fail when the file is present. Use ``_ = check(false);`` or
``_ = file?.readResult();`` to discard the outcome explicitly.

`Standard library <../index.rst>`__
