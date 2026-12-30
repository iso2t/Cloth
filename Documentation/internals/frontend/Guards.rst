.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

Guards and contracts
====================

In ``return 84 / divisor |divisor != 0|;``, the guard comes last in the
source and runs first. The parser stores the condition separately from the
operation. The checker can then use what it learns about ``divisor`` on each
path.

Parsing a condition
-------------------

Pipes delimit several kinds of guards. Match guards, `loop guards
<../../language/guards/Loops.rst>`_, `jump guards
<../../language/guards/Jumps.rst>`_, `assignment guards
<../../language/guards/Assignments.rst>`_ and `state guards
<../../language/guards/States.rst>`_ can skip work. The rules for `function
and method guards <../../language/guards/Preconditions.rst>`_, `struct and
class guards <../../language/guards/Invariants.rst>`_ and `declaration guards
<../../language/guards/Constraints.rst>`_ turn a failed check into an error.
See the `language reference <../../language/guards/index.rst>`__.

The parser uses `lookahead
<../../../Compiler/Frontend/src/parser/subs/expressions/lookahead.co>`_
to recognize a trailing guard by the separator or statement terminator
that follows it. It skips nested groups and comparison prefixes,
so the preceding value can still include bitwise OR. For an unbraced
loop the parser can tentatively parse the following statement. The
lexer still reports ``|=`` as one token. The syntax tree keeps separate
spans for the pipe and equals sign. In operator context the cursor
rejoins adjacent tokens for a compound assignment. See `guard spacing
<../../language/guards/index.rst#writing-conditions>`_.

Each top-level comma inside a boolean guard starts another expression.
The `list parser <../../../Compiler/Frontend/src/parser/subs/expressions/lists.co>`_
consumes commas inside calls. Type arguments and comparison groups
also consume their own commas. For a statement or match filter,
`parseGuard <../../../Compiler/Frontend/src/parser/subs/expressions/guards.co>`_
wraps each item of a list in a ``GroupExpression`` marked ``,`` for an
independent boolean check. It joins the groups with short-circuit ``&&``.
This keeps one test per branch and lets each successful check narrow the
next. See the `guard list parser fixture
<../../../Compiler/Tests/Frontend/Parser/guard-lists.co>`_ and
`semantic cases <../../../Compiler/Tests/Frontend/Semantic/guard-list-cases.test>`_.

Guarded statements
------------------

In ``int n |0..4| = 2;`` the ``BindingDeclaration`` holds a ``BindingTarget``,
a ``BindingGuard`` and the initializer, in that order. The guard spans
both pipes and contains the range expression. The checker resolves the
range at the local's numeric type and records its bounds for later
writes. See the `declaration guard parser fixture
<../../../Compiler/Tests/Frontend/Parser/declaration-guards.co>`_ and
`constraint cases <../../../Compiler/Tests/Frontend/Semantic/binding-constraints-cases.test>`_.

In a guarded loop, a ``LoopGuard`` occupies the loop's body slot. Its
children are the condition and the original body. This keeps the optional
``for`` step and the trailing ``while`` test in their usual positions.
The `statement checker <../../../Compiler/Frontend/src/semantic/statements/statements.co>`_
uses the same `branch checks
<../../../Compiler/Frontend/src/semantic/control_flow/branches.co>`_ as an
``if`` with no ``else``. The true branch can use facts established by the
guard. The `loop checker <../../../Compiler/Frontend/src/semantic/control_flow/loops.co>`_
records that the false branch can reach the next iteration even when the
body always returns. See the
`loop parser fixture <../../../Compiler/Tests/Frontend/Parser/loop-guards.co>`_
and `loop guard cases <../../../Compiler/Tests/Frontend/Semantic/loop-guard-cases.test>`_.

The parser finishes the entire jump, including any ``ResultList``, before
reading its trailing guard. The ``JumpGuard`` node stores its children in
evaluation order, with the condition first and the jump second. Each
child retains its own source span. Conditional checking can then narrow
the return expression on the true path and the following statements on
the false path. See the `jump parser fixture
<../../../Compiler/Tests/Frontend/Parser/jump-guards.co>`_ and
`jump guard cases <../../../Compiler/Tests/Frontend/Semantic/jump-guard-cases.test>`_.

``StateGuard`` also stores the condition first, followed by the guarded
``ExpressionStatement``. A bare ``-> Name`` initially parses as a cast,
and ``::name()`` can select a namespace function. After checking the
operation under the guard, the checker verifies that the resolved target
is a state or a state method. The join keeps only state memberships known
on every continuing path, including changes through aliases. See the
`state guard parser fixture <../../../Compiler/Tests/Frontend/Parser/state-guards.co>`_
and `state guard cases <../../../Compiler/Tests/Frontend/Semantic/state-guard-cases.test>`_.

``AssignmentGuard`` pairs a condition with the complete ``Assignment`` or
``Update``. The checker can use a null check in the guard to narrow the
target and the right-hand side. At the join it keeps presence facts
shared by all continuing paths. Moving a class instance, array or struct
on either path consumes the source binding for later uses. See the
`assignment parser fixture
<../../../Compiler/Tests/Frontend/Parser/assignment-guards.co>`_ and
`assignment guard cases <../../../Compiler/Tests/Frontend/Semantic/assignment-guard-cases.test>`_.

Function and method preconditions
---------------------------------

The `callable parser
<../../../Compiler/Frontend/src/parser/subs/function_parser.co>`_ places a
``CallableGuard`` after the parameters, with one child per precondition in
source order. The checked signature identifies the declaration that owns the
list.

An implementation may rename a parameter. The `guard resolver
<../../../Compiler/Frontend/src/semantic/checked/guards.co>`_ links an
override or implementation to the original declaration. The `callable guard
checker <../../../Compiler/Frontend/src/semantic/body/guards.co>`_ resolves
each condition in the original scope, then maps the facts from a successful
check to the implementation by parameter position. It also tracks
invalidations between conditions, since a later call can undo an earlier
guarantee.

Once all bodies have been checked, the `precondition checker
<../../../Compiler/Frontend/src/semantic/contracts/preconditions.co>`_ uses each
direct call's argument mapping to evaluate the guard with known values,
presence and lengths. It includes omitted defaults and the number of
variadic arguments. A known false result gives ``C3157``. A dynamic
comparison can leave enough information to prove a later check false.
When a condition could change an input, the checker leaves subsequent
tests to the runtime. Calls through function values also check at entry. See the
`callable parser fixture <../../../Compiler/Tests/Frontend/Parser/callable-guards.co>`_
and `callable guard cases <../../../Compiler/Tests/Frontend/Semantic/callable-guard-cases.test>`_.

Type invariants
---------------

The parser places a ``TypeGuard`` after the header and before the members.
Each invariant is a separate child. The symbol table gives the guard a
private receiver scope outside member lookup. The guard can then see fields
declared later and specialize with a generic receiver.

The `invariant checker
<../../../Compiler/Frontend/src/semantic/contracts/invariants.co>`_ rejects
explicit side effects before binding and implicit calls after resolving
operators. After body checking it tries the predicate with known struct
fields, simple primary constructor arguments and field initializers, or the
value of a direct field write. Unknown inputs require a runtime check. See the
`type guard parser fixture
<../../../Compiler/Tests/Frontend/Parser/type-guards.co>`_ and `type guard
cases <../../../Compiler/Tests/Frontend/Semantic/type-guard-cases.test>`_.

`Frontend <index.rst>`__
