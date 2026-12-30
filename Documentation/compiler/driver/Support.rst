.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Native code support
===================

A successful source check tells you that the program is well typed. To check
that the compiler can also generate native code for it, build an object for
the intended target. When building an executable, the compiler starts at
``main`` and follows the calls it makes. Source checking also examines
bodies in imported files that the executable never calls.

For separate objects, see `exported signatures <Libraries.rst#exported-signatures>`__.
For array elements and range counters, see `arrays and loops <Arrays.rst>`__.

Calls and results
-----------------

Native code can call top-level functions in the same file or in an imported
file. Cloth evaluates positional and named arguments in written order. It
then evaluates the defaults for omitted arguments in parameter order. A
default can read earlier parameters.

Helper functions can accept and return the types listed under `Local values
<#local-values>`__. Array parameters and results have independent cells.
Copying a class reference preserves the object's identity.

A `pipeline <../../language/expressions/Pipelines.rst>`__ evaluates
the input before the receiving call.

Calls to generic functions and directly selected methods use the concrete
types inferred or written at the call. A numeric bound can use the
standard library's ``Number``. Arithmetic uses the
concrete integer width and signedness, floating-point operation, or selected
operator body. See `generic types and functions <../../language/generics/index.rst>`_.

A helper can return several values. See `receiving results
<../../language/functions/ReturnValues.rst>`__ for binding and discarding them.

Numbers behind an interface
~~~~~~~~~~~~~~~~~~~~~~~~~~~

A function can return a concrete numeric value as ``Number``. Passing that
value to a ``Number`` parameter preserves its concrete type for ``is`` checks.
Two boxed primitives compare equal when their concrete types match and their
values compare equal under that type's ``==`` operator, even if their bounds
differ.

A plain signed 32-bit ``int`` fits directly in the interface handle. Other
primitive numbers share an immutable box while copies of the same type
and bit pattern are live. The last release removes the box from the
lookup table and makes its slot reusable. Boxing a constrained local
keeps a snapshot of its value and both bounds alive for as long as the
snapshot is used. See the `compiled lifetime checks
<../../../Compiler/Tests/Frontend/Driver/number-lifetime.co>`_.

A class that implements ``Number`` uses its existing object handle. When both
operands hold class instances, ``==`` and ``!=`` use the concrete left
receiver's public `comparison operators
<../../language/operators/Equality.rst#classes-and-interfaces>`_. See the
`boxing example
<../../../Compiler/Tests/Frontend/Driver/Inputs/boxed-number.co>`_ and
`Querying the Constrained state
<../../language/guards/Constraints.rst#querying-the-constrained-state>`_.

Choosing a method body
~~~~~~~~~~~~~~~~~~~~~~

For a virtual or interface call, the receiver's concrete class supplies the
implementation. The type at the call site supplies the argument names and
defaults. A class can inherit an interface's default body. The `method
dispatch example
<../../../Compiler/Tests/Frontend/Driver/Inputs/method-dispatch.co>`_ calls
the same two objects through both a base class and an interface.

A state call uses the active states of the instance after evaluating its
arguments. An unqualified call requires exactly one active implementation.
When two active states provide the method, a call such as
``player::Playing::status()`` selects one explicitly. All aliases observe
state entries and removals on the same instance.
See `named states <../../language/states/index.rst>`_.

Local values
------------

The scalar types accepted for helper arguments can also be stored in
locals, including nullable values. Native string locals accept literals,
copies, and conditional results. In the `string size example
<../../../Compiler/Tests/Frontend/Driver/Inputs/string-size.co>`_, ``text::size``
returns 0 for ``""`` and 5 for ``"Cloth"``. See `data providers
<../../language/objects/DataProviders.rst>`_ for how Unicode is counted.

Struct fields can hold scalars, strings, numeric ranges and nested structs,
including their nullable forms. They can also hold fixed-size and growable
arrays. In the `mixed array field example
<../../../Compiler/Tests/Frontend/Driver/Inputs/mixed-array-fields.co>`_,
copying a struct with an ``int[2]`` field and an ``int[]?`` field copies both
sets of elements and preserves the nullable field's presence.

Enum payloads can use scalar and string literals, array literals of either
kind and structs built from them. A nullable payload field can default to
``null``. In the `growable enum payload example
<../../../Compiler/Tests/Frontend/Driver/Inputs/enum-growable-payload.co>`_, a
case defaults to ``int[] numbers = [7, 42]``. Changing a local copy leaves the
next read of ``numbers`` equal to ``[7, 42]``.

A ``Number`` payload preserves the initializer's concrete type and value,
including inside a struct or fixed array. See the `numeric payload example
<../../../Compiler/Tests/Frontend/Driver/enum-number-payload.co>`_. For
assignment and copying, see `Structs
<../../language/declarations/Structs.rst>`_. For sizes and field offsets, see
`Aggregate storage layout <../storage/Aggregates.rst>`_.

Native code supports guarded field reads on nullable structs, including
chains such as ``box?.sample?.value``. See `guarded field reads
<../../language/expressions/MemberAccess.rst#guarded-field-reads>`_.

Generic class and struct fields use their concrete element types. Calling
a struct method on a mutable local, a stored field, or a cell in a fixed
or growable array can change that value. An earlier copy keeps its own
fields. On a nullable struct, a guarded call changes the stored payload
only when it is present.
See the `generic struct and class example <../../../Compiler/Tests/Frontend/Driver/Inputs/generic-specialization.co>`_.

Class references
----------------

Native code can call primary and secondary constructors, including those of
derived classes. Class and interface references use the same eight-byte
handle on both target widths. You can call methods and test the instance's
type with ``is``.

In the `class lifetime example
<../../../Compiler/Tests/Frontend/Driver/Inputs/class-lifetime.co>`__,
``sample``, ``base`` and ``view`` refer to one object. The call
``receive(std::move(sample))`` gives the function ownership. When it returns,
the ``Sample`` destructor prints ``42``, then the ``Base`` destructor prints
``11``. The aliases cannot keep the object alive. See `Object ownership
<../../language/ownership/index.rst>`_.

Fixed-size and growable arrays can hold class references. Copying an
array preserves each object's identity. The `class array example
<../../../Compiler/Tests/Frontend/Driver/Inputs/class-array-copy.co>`_ constructs
two instances at one call site and uses ``===`` to check which one each
array holds after replacement.

`Driver <index.rst>`__
