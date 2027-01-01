.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Symbols and operators
=====================

A symbol can mean different things in different positions. For example, ``?:``
introduces a default in ``int n ?: 1`` and chooses a fallback in ``n ?: 0``.
See `Operator precedence <operators/Precedence.rst>`__ for grouping and
`Keywords <lexical/Keywords.rst>`__ for words such as ``is`` and ``when``.

Declarations and calls
----------------------

* ``=`` initializes a `mutable binding <bindings/Variables.rst>`__,
  `assigns a value <bindings/Assignment.rst>`__, starts an
  `expression body <functions/Declarations.rst>`__ or names an
  `argument <functions/Arguments.rst>`__.
* ``:=`` introduces an `immutable binding <bindings/Variables.rst>`__.
* ``?`` marks a `nullable type <types/Nullable.rst>`__.
* ``?:`` supplies a `parameter default <functions/Parameters.rst>`__
  or a `fallback for a missing value <types/Nullable.rst#fallback-values>`__.
* ``...`` introduces a `match <control-flow/Match.rst>`__, declares a
  `variadic parameter <functions/Variadics.rst>`__ or
  `fills the remaining cells <arrays/FixedSize.rst#filling-the-remaining-cells>`__.
* ``_`` discards a `result <functions/ReturnValues.rst>`__, requests
  `type inference <generics/TypeArguments.rst>`__, infers a
  `repetition count <arrays/FixedSize.rst#repeating-a-value>`__, matches
  `any value <control-flow/Patterns.rst>`__ or supplies a
  `pipeline input <expressions/Pipelines.rst>`__.
* ``<`` and ``>`` enclose `result types <functions/ReturnValues.rst>`__,
  `type arguments <generics/TypeArguments.rst>`__ or a numeric width.
* ``(`` and ``)`` delimit `calls <functions/Arguments.rst>`__ or group
  expressions. ``,`` separates arguments and results. ``{`` and ``}``
  delimit blocks and `struct values <declarations/Structs.rst>`__.
  ``;`` ends a `statement <lexical/SourceFiles.rst>`__ or separates a
  `repeated value from its count <arrays/FixedSize.rst#repeating-a-value>`__.

Access, storage and movement
----------------------------

* ``.`` and ``?.`` select `members <expressions/MemberAccess.rst>`__.
  A leading ``.`` can construct a `variant case <declarations/Variants.rst>`__
  or name a case in a `pattern <control-flow/Patterns.rst>`__.
* ``::`` qualifies a `name <names/Namespaces.rst>`__, selects a
  `provider <objects/DataProviders.rst>`__, invokes a
  `constructor <objects/Construction.rst>`__ or calls a
  `state method <states/Methods.rst>`__.
* ``#`` selects a `declaration in a file <names/NameResolution.rst>`__.
  ``#"`` starts an `interpolated string <expressions/Interpolation.rst>`__.
* ``&`` declares a `reference <types/References.rst>`__ or takes an
  address. ``*`` declares or dereferences a `pointer <types/Pointers.rst>`__.
* ``[]`` denotes an `array <arrays/index.rst>`__ or
  `indexing <expressions/Indexing.rst>`__. ``[]?`` and ``[]=`` declare
  a validator and setter. A single ``[`` opens a subscript and ``]`` closes it.
  In ``word[7..4]`` the endpoints specify a
  `bit slice <operators/BitSlices.rst>`__ inclusive of both positions.
* ``foreach`` defines `collection iteration <../stdlib/collections/Snapshot.rst>`__.
* ``->`` performs a `conversion <expressions/Conversions.rst>`__ or
  `enters a state <states/Transitions.rst>`__. ``<-`` leaves a state
  or introduces a `loop source <control-flow/Iteration.rst>`__.
  Inside an `assembly operand list <interop/Registers.rst>`__, ``<-``
  supplies an input, ``->`` captures an output and ``<->`` does both.
* ``|>`` passes a value to the next `pipeline stage <expressions/Pipelines.rst>`__.

Operations and conditions
-------------------------

* ``+``, ``-``, ``*``, ``/``, ``%`` and ``**`` perform
  `arithmetic <operators/Arithmetic.rst>`__.
* ``==``, ``!=`` and ``===`` compare `equality or identity <operators/Equality.rst>`__.
  ``<``, ``<=``, ``>`` and ``>=`` compare `order <operators/Comparison.rst>`__.
* ``&&``, ``||`` and ``!`` are `logical operators <operators/Logical.rst>`__.
* ``&``, ``|``, ``^``, ``~``, ``<<`` and ``>>`` perform
  `bitwise operations <operators/Bitwise.rst>`__. ``~`` also introduces
  a `destructor <declarations/Classes.rst>`__.
* ``|`` delimits `guards <guards/index.rst>`__. In a
  `quantified comparison <operators/Comparison.rst>`__ or a
  `pattern <control-flow/Patterns.rst>`__, ``|(a, b)`` tests either
  alternative and ``&(a, b)`` requires both.
* ``..`` and ``..=`` construct ranges. ``:`` tests `membership
  <operators/Membership.rst>`__ or separates an `import selection
  <names/Imports.rst>`__, a `bound <generics/Bounds.rst>`__ or a
  `base class <objects/Inheritance.rst>`__ from its name.
* ``++``, ``--``, ``+=``, ``-=``, ``*=``, ``/=``, ``%=``, ``**=``, ``&=``,
  ``|=``, ``^=``, ``<<=`` and ``>>=`` are `updates <bindings/Assignment.rst>`__.
  ``&&=``, ``||=`` and ``?:=`` are `conditional assignments
  <bindings/ConditionalAssignment.rst>`__.

Text and comments
-----------------

* ``'`` encloses a `character <types/Characters.rst>`__. ``"`` encloses
  a string and ``"""`` encloses `raw text <lexical/Literals.rst#characters-and-strings>`__.
* ``//`` starts a `line comment <lexical/Comments.rst>`__. ``/*`` and ``*/``
  enclose a block comment.
* A backtick (U+0060) is a separate token. It has no grammatical use
  in a Cloth expression.

`Language reference <index.rst>`__
