.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

C declarations
==============

Put a C preamble after the file's ``using`` imports and before its first
declaration. Braces enclose ordinary C. Bind a function from the header
with its C name, then call it by its Cloth name.

.. code-block:: text

   interop<C> {
       #include "add.h"
   }
   fn<int<32>> addOne(int<32> n) = interop<C>("add_one");
   pub fn<int> main() = addOne(41);

If ``add.h`` declares ``int add_one(int n);``, the Cloth name
``addOne`` selects that C function. A caller passes an integer and
receives an integer. Supply the implementation at
`link time <../../compiler/driver/C.rst>`_.

Wrapping a C operation
----------------------

To wrap a macro, give the Cloth function a C body. Suppose ``meter.h``
defines ``METER_READY`` as ``0x100``. The function below converts the set
bit to ``true``, and the program exits with 42.

.. code-block:: text

   interop<C> {
       #include "meter.h"
   }
   fn<bool> ready(int<32> flags) = interop<C> {
       return flags & METER_READY;
   };
   pub fn<int> main() = if (ready(256)) 42 else 1;

Named bindings must match the header's prototype. To expose a C predicate
declared as ``int meter_ready(void);`` as a Cloth ``bool``, use a C body
such as ``fn<bool> ready() = interop<C> { return meter_ready() != 0; };``.

Write C statements inside the body, including the C ``return``. The closing
``};`` ends the Cloth declaration. Use the Cloth parameter names directly in
C. Each must be a C identifier that keeps its spelling after preprocessing. A
``final`` parameter is ``const`` inside C.

All C bodies in a Cloth file share its C preambles in source order.
You can put `assembly preambles <Assembly.rst>`__ between them. Clang
checks every C binding and body in declaration order, including unused
functions. Errors inside a body point to the original Cloth file.

Headers and source files
------------------------

Cloth matches braces before C preprocessing. Keep the block balanced as
written. Put code whose braces depend on macro expansion in a header.

Quoted includes search beside the Cloth source, then in directories passed
with ``--c-include``. Provide one ``--c-source`` per companion translation unit.
Include the same header in the C implementation so its compiler checks the
definition too.

See `Scalar types <CallingC.rst>`_ and the
`native safety requirements <Safety.rst>`_ before writing a binding.

`Interop <index.rst>`__
