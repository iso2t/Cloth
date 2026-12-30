.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Structs
=======

A struct is a value with named fields. Write ``typedef<struct>``,
the type name and the declarations of its members.

Declare fields before functions, methods, and operators.
Each field list ends with a semicolon and can contain several fields
separated by commas. Wrap a list in ``pub { ... }`` to make every field
in it public.

.. code-block:: text

   typedef<struct> Inner {
       pub { bool ready, int<12> value; }
   }
   typedef<struct> Sample {
       pub { bool tagged, Inner inner; }
   }

   pub fn<int> main() {
       Sample sample = {true, {true, 42}};
       def original := sample;
       sample.inner.value = 7;
       return sample.inner.value -> int
           |sample.tagged, sample.inner.ready, original.inner.value == 42|;
       return 1;
   }

A literal such as ``{true, {true, 42}}`` initializes the fields in
declaration order. Cloth evaluates each initializer once. If one returns
from the function, Cloth skips the remaining fields.

Copying a struct copies its nested structs too. If a field owns a class
instance, the copy gets an alias to that instance. See `Arrays and struct
fields <../ownership/AggregateOwnership.rst#arrays-and-struct-fields>`_.

The write changes ``sample.inner.value``, and the earlier copy still holds
42. All three `return guards <../guards/Jumps.rst>`_
pass, so the program returns 7. Numeric fields of a mutable local also
support compound assignment and standalone increment or decrement.

A struct can have nullable fields, and the struct itself can be nullable. A
struct with all its fields set to zero still counts as present. Check the
struct for ``null`` before reading or updating its fields.

Copying a range field preserves both endpoints and whether the end is
included. In the `range field example
<../../../Compiler/Tests/Frontend/Driver/Inputs/struct-range-fields.co>`_,
``window.bounds`` holds ``13..=15`` when the program copies the struct.
After ``window.bounds = null``, the check ``15 : saved.bounds`` still succeeds.

A struct's storage must be finite. A field cannot contain the same struct
again by value, even through another struct or a nullable field. A class
reference can link a struct back to an object that holds it.

To require a relationship between fields, declare a
`type invariant <../guards/Invariants.rst>`_.

`Declarations <index.rst>`__
