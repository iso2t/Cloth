.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Methods and functions on a type
===============================

Call a function declared with ``fn`` through its type, as in
``Action.fromCode(7)``. Call a method declared with ``mt`` through an
instance, as in ``action.matches(7)``. Classes, structs, enums and variants
can declare both. Only the method receives the instance as ``self``.

.. code-block:: text

   pub typedef<class> Action(int code) {
       pub fn<self> fromCode(int code) = self::new(code);
       pub mt<bool> matches(int code) = self.code == code;
   }

   fn<bool> example() {
       def action := Action.fromCode(7);
       return action.matches(7);
   }

Inside a method you can read fields and call other methods by name. In
``matches``, the parameter ``code`` shadows the field. Write ``self.code`` to
read the field and ``code`` to read the argument.
In a `variant method <../declarations/Variants.rst#methods-operators-and-equality>`__,
match ``self`` to bind fields of the active case.

In a type annotation, ``self`` means the enclosing type with its type
arguments. In a state method it means the host type. A function on a type
can use this spelling in its signature and in ``self::new(...)``. It can
also use the type's private members.

The factory calls the primary constructor. A caller that imports ``Action``
can write ``Action.fromCode(7)`` or ``Action::new(7)``. A function on a generic type uses
the owner's type arguments, as in ``Box<int>.of(41)``.

See `Method dispatch <Dispatch.rst>`_ for overridden methods and
`Function declarations <../functions/Declarations.rst>`_ for result
types and bodies.

`Objects <index.rst>`__
