.. SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

From source to a checked program
================================

An imported call such as ``identity(42)`` crosses two file scopes. The
frontend finds the public declaration, checks its signature and records
which parameter receives ``42``. The backend gets that decision along with
the syntax tree. The `two-file example
<../../../Compiler/Tests/Frontend/Driver/Inputs/imported-calls/>`_ exercises the
handoff with a real object file.

Source and declarations
-----------------------

``SourceFile`` keeps the original UTF-8 text and path. Each ``TokenSpan``
visits that file, so the owner must keep it alive through diagnostics and
code generation. The driver owns the entry file and its ``SourceUnit``.
For an import, the loader moves both objects into ``SymbolTable.imports``
after collecting declarations.

To inspect `a declaration and its updates
<../../../Compiler/Tests/Frontend/Driver/grouped-bindings.co>`_, run these
commands from the repository root. The internal driver modes ``-P`` and
``-S`` stop after parsing and symbol collection respectively.

.. code-block:: sh

   cloth -L --src Compiler/Tests/Frontend/Driver/grouped-bindings.co
   cloth -P --src Compiler/Tests/Frontend/Driver/grouped-bindings.co
   cloth -S --src Compiler/Tests/Frontend/Driver/grouped-bindings.co

The `token table <../Flags.rst#lexer-modes>`_ shows one token for
``?:=``. In the tree, the ``BindingTarget`` for ``bonus`` carries a
``?`` modifier. The next target, ``enabled``, starts a ``def`` group.
The symbols include both results of ``velocity``. Run the compiler
without an inspection flag to check local types and writable storage.

The parser records module paths for both header imports and
`fully qualified names <../../language/source/Namespaces.rst#fully-qualified-names>`_
on the source unit. Rewinding a speculative parse also discards its paths.
Before signature checking, the `import resolver
<../../../Compiler/Frontend/src/semantic/imports/resolution.co>`_ follows these paths
and binds each ``#`` selection under its complete spelling in the consuming
file. For example, ``std::console#input()`` is a ``CallExpression`` named
``std::console#input``. The usual call checker sees the public overloads.
A type such as ``std::random#Random`` resolves to the same declaration
as ``std::Random`` after a header import.

An ``ImportGroup`` has one ``ImportDeclaration`` and one ``ModulePath``
per file. For ``using std::{ console, fs = paths: FilePath = Path };``,
the second path's value is ``std::paths``. Its ``groupPrefix`` points to
``std`` and its token range ``[first, past)`` covers ``paths``. This
keeps diagnostics on the original tokens even when the prefix and file
are separated. Each path records whether the directive was public.

The parser attaches ``fs`` as an ``ImportAlias`` child of the declaration
and ``FilePath`` as an ``ImportAlias`` child of the ``Path`` selection.
The resolver `walks the namespace path
<../../../Compiler/Frontend/src/semantic/imports/connections.co>`_ to build
an `ImportScope <../../../Compiler/Frontend/src/semantic/imports/model.co>`_.
It records the source and destination scopes, where to look for forwarded
names and whether the import can see private declarations.
`selectName <../../../Compiler/Frontend/src/semantic/imports/bindings.co>`_ looks up
``Path`` and installs it as ``fs::FilePath`` in the consuming file.
Public selections forward the source spelling.
`TypeNames <../../../Compiler/Frontend/src/semantic/symbols/type_names.co>`_
records the file-qualified names of types reached through either alias.

When a selection extends a namespace imported from another file,
`namespaceAt <../../../Compiler/Frontend/src/semantic/symbols/namespaces.co>`_
creates a local view and copies the public bindings into it. Further
selections extend that view. Other files still see the original namespace.
In the `namespace selection tests
<../../../Compiler/Tests/Frontend/Semantic/namespace-selections.test>`_,
``Helper.co`` imports ``sub``. Its caller selects only ``add`` from the
same namespace, so ``program::sub`` remains unavailable there.

After binding imports, the resolver opens namespaces using the members
already visible to the file. Each `import view
<../../../Compiler/Frontend/src/semantic/imports/views.co>`_ records the
source, destination and header separately from the bindings. On a failed
qualified lookup, these records let the checker identify an omitted
public name and label its selection without changing what the file can
access. See the `rendered diagnostic
<../driver/Diagnostics.rst#a-name-missing-from-a-selection>`_.

`TypePath <../../../Compiler/Frontend/src/semantic/types/names.co>`_
separates the enclosing scopes from the names to look up inside them.
In ``demo::api::Outer.Inner``, `symbol lookup
<../../../Compiler/Frontend/src/semantic/types/lookup.co>`_ resolves
``demo::api`` first, then finds ``Outer`` and its nested type ``Inner``.
In ``demo::api::lib.Types#Outer.Inner``, the first lookup uses the
entire file-qualified name ``demo::api::lib.Types#Outer``. Both paths
retain ``Outer.Inner`` as the short name for diagnostics.

Generic argument lists store type names as text. The
`type resolver <../../../Compiler/Frontend/src/semantic/types.co>`_ and
`generic substitution <../../../Compiler/Frontend/src/semantic/generics/substitution.co>`_
use the same qualified spelling for a selected type. This preserves its
identity when a caller and a callee use different spellings. The
`qualified name tests <../../../Compiler/Tests/Frontend/Semantic/qualified-names.test>`_
cover both matching arguments and distinct types with the same short name.

The `parser <../../../Compiler/Frontend/src/parser/parser.co>`_ uses the
same path for both kinds of file. The lexer owns the raw token array.
The `source unit <../../../Compiler/Frontend/src/ast/source_unit.co>`_
constructor visits the lexer one token at a time and builds its own
sequence without newlines. The lexer and its array go out of scope
before parsing starts. The ``-L`` printer visits the lexer directly
so it sees the original tokens. Keep the original spelling for
`diagnostic labels <../../../Compiler/Diagnostics/README.rst>`_ and use
normalized names for identifier comparisons. The
`symbol table reporting helpers
<../../../Compiler/Frontend/src/semantic/symbols/diagnostics.co>`_ pass
the original byte offsets for each label to the renderer.

The driver owns one `identifier normalizer
<../../../Compiler/Frontend/src/util/unicode_identifier.co>`_ for the
entry file, its imports and native link names. Exact matches and pairs of
ASCII names skip normalization. For other comparisons, the normalizer
uses two `native buffers <../../../Compiler/Support/src/api.co>`_ so it can
compare both spellings in Unicode normalization form C (NFC). Each
buffer holds decomposed UTF-32 scalars, then the UTF-8 result in the
same storage. Leave space for the trailing zero and compare only the
bytes written.

Directory entries and link names keep their own strings. The
`saved identifier test <../../../Compiler/Tests/Frontend/Driver/compiler-contracts.co>`_
checks that a saved key survives reuse and cleanup. The
`module name test <../../../Compiler/Tests/Frontend/Driver/unicode-module-name.co>`_
links separately compiled files that spell the same name differently.

The `expression parser <../../../Compiler/Frontend/src/parser/subs/expression_parser.co>`_
starts with a `prefix or primary expression
<../../../Compiler/Frontend/src/parser/subs/expressions/prefix.co>`_.
The `postfix parser <../../../Compiler/Frontend/src/parser/subs/expressions/postfix.co>`_
attaches member access, indexing and matches before the
`infix parser <../../../Compiler/Frontend/src/parser/subs/expressions/infix.co>`_
applies operator precedence. For ``n is low + 1..=high << 1``, the
`type test parser <../../../Compiler/Frontend/src/parser/subs/expressions/type_tests.co>`_
parses the right side of ``is`` at range precedence. If the outermost
operator is not a range, it rewinds to the start of the operand.
See the `precedence test
<../../../Compiler/Tests/Frontend/Parser/precedence.co>`_.

A ``QuantifiedComparison`` stores the source expression once. The
`pattern parser <../../../Compiler/Frontend/src/parser/subs/expressions/patterns.co>`_
builds the second child by joining comparisons with short-circuit ``||`` or
``&&`` nodes. The `comparison checker
<../../../Compiler/Frontend/src/semantic/expressions/conditions.co>`_
links each ``ComparisonSubject`` to the original expression in the
local reference table. This gives each comparison its own
overload and operand contexts. Lowering saves the value before the first
test and restores the enclosing subject after a nested comparison.
A write to the original slot can invalidate a presence proof about that
slot while leaving the captured value unchanged. See the
`parser fixture <../../../Compiler/Tests/Frontend/Parser/quantified-comparisons.co>`_
and `checking examples <../../../Compiler/Tests/Frontend/Semantic/quantified-comparisons.test>`_.

The `match parser <../../../Compiler/Frontend/src/parser/subs/expressions/matches.co>`_
puts the subject first in a ``MatchExpression``, followed by test and body
pairs and an optional unguarded ``when _`` body. ``firstTest()`` and ``isArm()`` let
conditional visitors skip the subject and distinguish tests from results.
For a named match, ``MatchSubject`` wraps the operand and carries the
binding name. Check the operand in the outer scope, then bind the value
once in a scope shared by the tests and arm bodies.

Each ``MatchPattern`` wraps a comparison against a ``ComparisonSubject``.
The parser combines a pattern and its guard with a short-circuit ``&&``.
Its right operand is a ``GroupExpression`` marked with ``|`` so the
checker can identify the guard. For a guarded wildcard that group is
the entire test. A direct jump uses the ordinary statement node as
the arm body. See the `match parser fixture
<../../../Compiler/Tests/Frontend/Parser/match-expressions.co>`_.

The `coverage checker <../../../Compiler/Frontend/src/semantic/control_flow/match_patterns.co>`_
tracks which values each pattern certainly accepts and which it might
accept. A guard contributes no guaranteed coverage. If earlier arms
already cover every possible input to a later arm, that arm is
unreachable. After the last arm, any uncovered input is an error,
including in a statement. See the `match checking examples
<../../../Compiler/Tests/Frontend/Semantic/match-cases.test>`_.

The parser uses the same pipe delimiters for match guards,
`loop guards <../../language/statements/ControlFlow.rst#loop-guards>`_,
`jump guards <../../language/statements/ControlFlow.rst#jump-guards>`_,
`assignment guards <../../language/statements/Bindings.rst#assignment-guards>`_,
`function and method guards <../../language/expressions/Calls.rst#function-and-method-guards>`_,
`struct and class guards <../../language/types/Declarations.rst#struct-and-class-guards>`_,
`state guards <../../language/objects/States.rst#state-guards>`_ and
`declaration guards <../../language/statements/Bindings.rst#numeric-binding-constraints>`_.

The parser uses `lookahead
<../../../Compiler/Frontend/src/parser/subs/expressions/lookahead.co>`_
to recognize a trailing guard by the separator or statement terminator
that follows it. It skips nested groups and comparison prefixes,
so the preceding value can still include bitwise OR. For an unbraced
loop the parser can tentatively parse the following statement. The
lexer still reports ``|=`` as one token. The syntax tree keeps separate
spans for the pipe and equals sign. In operator context the cursor
rejoins adjacent tokens for a compound assignment. See `guard spacing
<../../language/expressions/Operators.rst#guard-pipes-and-bitwise-or>`_.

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

The `binding checker
<../../../Compiler/Frontend/src/semantic/statements/bindings.co>`_ builds a
`BindingPlan <../../../Compiler/Frontend/src/semantic/statements/bindings/annotations.co>`_
that pairs each eager target's type hint with the annotation that supplied it.
An empty hint requests independent inference. The `eager binding checker
<../../../Compiler/Frontend/src/semantic/statements/bindings/eager.co>`_
shares the result count check with assignments. For a reference, it
`captures the storage path
<../../../Compiler/Frontend/src/semantic/statements/bindings/storage.co>`_
before the new name can shadow its source. A `deferred block
<../../../Compiler/Frontend/src/semantic/statements/bindings/deferred.co>`_
uses the declared types as its return signature and saves its writes
for later reads.

An ``Assignment`` stores its targets before the source, while every child
of an ``Update`` is a target. The `update checker
<../../../Compiler/Frontend/src/semantic/statements/updates.co>`_ records the storage
type, operand type, operator body and operand projection per target and
specialization. This keeps operator selection separate from any call
used to obtain a destination or produce several results.

Use ``Node.targetCount()`` to locate the source of an assignment.
One source child can represent a scalar broadcast, a ``ResultList``
or a call with multiple results. Only a result list has a separate
syntax node for each operand. Preserve the type annotation's source
span when expanding a group so an inherited type error can identify
both the annotation and the failing initializer.

For plain multiple assignment, inspect declarations for contextual
types before checking the producer. Resolve each writable place in
store order, so an earlier store can establish presence for a later
index. An indexed setter uses its corresponding result type during
overload selection.

For an update of a constrained local, save its known value before
checking the operands. A later operand can change a local read by an
earlier one. Use a constant proof only when it describes the value at
the point of evaluation. Otherwise leave the range check to the store.
See the `update cases
<../../../Compiler/Tests/Frontend/Semantic/grouped-updates-cases.test>`_.

The `conditional assignment checker
<../../../Compiler/Frontend/src/semantic/statements/conditional_updates.co>`_ uses
the declared storage type even when a read would see the payload.
Check each optional operand against its skipped path. Track the original
nullable slots through intervening writes and merge borrow targets.
The `lifetime pass <../../../Compiler/Frontend/src/semantic/ownership/move_lifetime.co>`_
visits a shared operand once and merges each possible move with the
skipped path. See the `conditional assignment cases
<../../../Compiler/Tests/Frontend/Semantic/conditional-updates-cases.test>`_.

The `callable parser <../../../Compiler/Frontend/src/parser/subs/function_parser.co>`_
places a ``CallableGuard`` after the parameters, with one child per
precondition in source order. The checked signature identifies the
declaration that owns the list. The `guard resolver
<../../../Compiler/Frontend/src/semantic/checked/guards.co>`_ links an override
or implementation to that declaration even when it renames a parameter.
The `callable guard checker
<../../../Compiler/Frontend/src/semantic/body/guards.co>`_ resolves each
condition in its original scope and maps facts from the true path to the
implementation by parameter position. It replays invalidations between
conditions so a later call can clear an earlier proof.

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

The parser places a ``TypeGuard`` after the header and before members.
Each invariant is a separate child. The symbol table gives the guard a
private receiver scope outside member lookup. This lets it see fields
declared later and specialize with a generic receiver. The `invariant
checker <../../../Compiler/Frontend/src/semantic/contracts/invariants.co>`_ rejects
explicit effects before binding and implicit calls after resolving
operators. After body checking it tries the predicate with known struct
fields, simple primary constructor arguments and field initializers, or
the value of a direct field write. It leaves unknown inputs to the
runtime. See the `type guard parser fixture <../../../Compiler/Tests/Frontend/Parser/type-guards.co>`_
and `type guard cases <../../../Compiler/Tests/Frontend/Semantic/type-guard-cases.test>`_.

The driver creates one `SymbolTable
<../../../Compiler/Frontend/src/semantic/symbol_table.co>`_ for the entry
file and its imports. Each `source file
<../../../Compiler/Frontend/src/semantic/symbols/files.co>`_ has a
zero-based index and its own root scope. The `symbol arena
<../../../Compiler/Frontend/src/semantic/symbols/arena.co>`_ assigns
symbol and entry IDs starting at one. Zero marks a missing symbol or
the end of an entry chain.

Each symbol has a ``ScopeInfo`` record with the first and last entries,
the next field or enum case ordinal and the type guard's symbol ID.
`Declaration collection
<../../../Compiler/Frontend/src/semantic/symbols/collection.co>`_ assigns
ordinals independently in each scope. In the `enum payload fixture
<../../../Compiler/Tests/Frontend/Driver/enum-case-payloads.co>`_,
``Theme.Light`` is case zero even though two fields precede it.

Each `entry <../../../Compiler/Frontend/src/semantic/symbols/model.co>`_
binds a name to a symbol. `Scope lookup
<../../../Compiler/Frontend/src/semantic/symbols/lookup.co>`_ walks entries
in insertion order and checks whether each binding is local or exported.
Overloads share a name and retain their own signatures.

During `import discovery
<../../../Compiler/Frontend/src/semantic/imports/discovery.co>`_, the checker
follows imports from the entry file. One `ModuleLocator
<../../../Compiler/Frontend/src/semantic/imports/lookup.co>`_ caches directory
entries for the duration of discovery. It checks module mappings and searches
the source directory and the selected `standard library directory
<../../../Compiler/Frontend/src/semantic/imports/paths.co>`_.
The `source loader <../../../Compiler/Frontend/src/semantic/imports/sources.co>`_
reuses a source by canonical path and, when a native module supplies
generated imports, by owning module. This lets two libraries share a
source file and resolve its generated imports independently.

The resolver repeats public selections until no file gains another
export. In the `public import tests
<../../../Compiler/Tests/Frontend/Semantic/public-imports.test>`_,
``Left`` and ``Right`` import each other. Both paths to ``Item`` lead to
the same declaration. The resolver then binds local imports in order
of namespace depth before opening namespaces and resolving ``#`` names.
Finally, the `prelude pass
<../../../Compiler/Frontend/src/semantic/imports/prelude.co>`_ adds names from
``std/prelude.co`` wherever the file has no binding for them. See the
`prelude lookup rules <../../language/source/Namespaces.rst#standard-library-prelude>`_.
Resolving signatures across these scopes before checking bodies
allows a call to a later declaration and mutually recursive functions.
See `import resolution <../../../Compiler/Frontend/src/semantic/imports/resolution.co>`_.

Each import pass uses one `CompilerPaths
<../../../Compiler/Frontend/src/file/compiler_path.co>`_ to resolve the
entry file once and reuse native storage across lookups. The entry keeps
its original spelling for diagnostics. A resolved name lives in a Cloth
string before the next lookup can overwrite the buffer. If resolution
or UTF-8 decoding fails, the caller keeps the requested spelling.
If a POSIX path exceeds the fixed buffer, the `buffer owner
<../../../Compiler/Support/include/cloth/native_buffer.h>`_ takes over
the allocation returned by ``realpath``.

Option parsing, entry loading, import resolution, output validation
and publication each own their path buffers. The driver releases the
validation buffers before lowering starts. On Windows, the
`path converter <../../../Compiler/Support/include/cloth/windows_path.h>`_
uses one ``NativeBuffer`` for a terminated wide path. The
`source reader <../../../Compiler/Frontend/src/file/source_file.co>`_
copies each file identity before converting another path and uses
the second buffer for directory search state. On every platform, a
successful open gives a local ``DirectorySearch`` ownership of the
search handle. The reader decodes each borrowed name before calling
``next()`` again. The search destructor calls ``FindClose`` or ``closedir``
before the caller can reuse the buffer.
The `file buffer test <../../../Compiler/Tests/Frontend/Driver/compiler-contracts.co>`_
checks that repeated scans release their handles and that names and
source bytes survive later scans and output writes.

Resolving signatures
--------------------

The `signature pass <../../../Compiler/Frontend/src/semantic/signatures.co>`_
`builds a signature
<../../../Compiler/Frontend/src/semantic/signatures/declaration.co>`_
for each symbol and stores it in a ``DeclarationInfo`` record.
It collects `parameters and results
<../../../Compiler/Frontend/src/semantic/signatures/callables.co>`_,
`parent types <../../../Compiler/Frontend/src/semantic/signatures/parents.co>`_
and `type parameters
<../../../Compiler/Frontend/src/semantic/signatures/type_parameters.co>`_
in declaration order. In the `constructor bound tests
<../../../Compiler/Tests/Frontend/Semantic/checked-program-cases.test>`_,
the bound in ``construct<T: new(int value)>`` adds a function symbol for
the constructor. The pass keeps reading the symbol table as it grows
so that this function gets its own signature.

For an operator, `OperatorForm
<../../../Compiler/Frontend/src/semantic/signatures/operators.co>`_
records the spelling, type selector, operand count, provider syntax and
receiver position. The checker uses these facts to validate the operands
and determine the result. It leaves an inferred result as ``auto`` until
the body pass checks the expression.

Once all signatures are available, the checker can resolve array lengths
that depend on later constants. It verifies the `standard library Range layout
<../../../Compiler/Frontend/src/semantic/signatures/library_layouts.co>`_
before checking `applied types
<../../../Compiler/Frontend/src/semantic/signatures/applied_types.co>`_
and `overload declarations
<../../../Compiler/Frontend/src/semantic/signatures/overloads.co>`_.
In the `index validator test
<../../../Compiler/Tests/Frontend/Semantic/index-validator.co>`_,
``Slots`` declares an index setter with a ``usize`` index. The checker reports
``C3093`` because the same type must declare a matching ``[]?`` validator.

Bodies, defaults, and instances
-------------------------------

The `body pass <../../../Compiler/Frontend/src/semantic/bodies.co>`_ first
follows `references to type-qualified constants
<../../../Compiler/Frontend/src/semantic/body/constants.co>`_ so a cycle
points to the reference that closes it. It checks operators before other
declarations because an earlier caller may need an `inferred operator result
<../../../Compiler/Frontend/src/semantic/body/operators.co>`_. After checking
declarations and validating generic templates, it processes concrete
specializations. Checking one specialization can add more to the queue.

`BodyCheckState <../../../Compiler/Frontend/src/semantic/checked_program.co>`_
tracks each declaration and specialization independently. A body starts
as ``Unchecked``. While it is ``Checking``, a request for its constant
value, borrow source or inferred operator result can reveal a cycle.
If a caller needs a specialization early, the pass skips its queue entry
once it is ``Checked``. In the `operator tests
<../../../Compiler/Tests/Frontend/Semantic/operator-cases.test>`_,
the ``+`` operator on ``Gauge`` has separate bodies for ``int<8>`` and
``int<16>``. A second call at ``int<8>`` reuses the inferred result type.

`bodyFor <../../../Compiler/Frontend/src/semantic/body/checking.co>`_ creates a
`Body <../../../Compiler/Frontend/src/semantic/body_checker.co>`_ with two IDs.
``context`` identifies the declaration whose scope supplies the names.
``body`` selects the `specialized types
<../../../Compiler/Frontend/src/semantic/body/types.co>`_ and expression facts.
The checker resolves names even after an unconditional transfer. It can
save the `exit flow <../../../Compiler/Frontend/src/semantic/body/flow.co>`_
before checking an unreachable operand and restore it afterward so the
operand's writes and jumps cannot change the exit.

`Local bindings <../../../Compiler/Frontend/src/semantic/body/bindings.co>`_
carry identity and lifetime information. The checker also tracks
`array dimensions and type metadata
<../../../Compiler/Frontend/src/semantic/body/values.co>`_ when known.
The `narrowing rules <../../../Compiler/Frontend/src/semantic/body/narrowing.co>`_
associate each proof with a `storage path
<../../../Compiler/Frontend/src/semantic/body/paths.co>`_. For example, if
``items[2] != null`` holds for a local array, the
`write checker <../../../Compiler/Frontend/src/semantic/body/writes.co>`_
keeps the proof after ``items.removeAt(3)``. It discards the proof after
``items.removeAt(0)`` because the indices have shifted. See the
`array slot test <../../../Compiler/Tests/Frontend/Driver/array-slot-presence.co>`_.

The `callable checker <../../../Compiler/Frontend/src/semantic/body/callables.co>`_
checks each `parameter default
<../../../Compiler/Frontend/src/semantic/body/parameters.co>`_ before binding
that parameter. Earlier parameters are already in scope. The declaration's
`access rules <../../../Compiler/Frontend/src/semantic/body/access.co>`_
apply even when every caller supplies the argument explicitly.
`Primary constructors <../../../Compiler/Frontend/src/semantic/body/constructors.co>`_
keep the header parameters in scope for parent arguments and field
initializers. For an `enum payload
<../../../Compiler/Frontend/src/semantic/body/enum_payloads.co>`_, a constant
expression can request one field without evaluating the other fields of
the same case.

The `member checker
<../../../Compiler/Frontend/src/semantic/expressions/members.co>`_ resolves the
`receiver <../../../Compiler/Frontend/src/semantic/expressions/members/receivers.co>`_
before looking up a field, provider or method. For a state-qualified call,
`MemberLookup <../../../Compiler/Frontend/src/semantic/expressions/members/lookup.co>`_
keeps the host type and the state qualifier so the
`method checker <../../../Compiler/Frontend/src/semantic/expressions/members/methods.co>`_
can select the right state methods.

The `call checker <../../../Compiler/Frontend/src/semantic/expressions/calls.co>`_
keeps the chosen declaration and its specialized body together in a
`SelectedCall <../../../Compiler/Frontend/src/semantic/expressions/calls/specialization.co>`_.
It `records the mapping
<../../../Compiler/Frontend/src/semantic/expressions/calls/dispatch.co>`_
from arguments to parameters. Arguments run in written order, even when
named arguments appear in a different order from the parameters. A nested call can
write through a `borrow <../../../Compiler/Frontend/src/semantic/body/borrows.co>`_.
After checking the arguments, verify that the method's
`receiver proofs <../../../Compiler/Frontend/src/semantic/body/receivers.co>`_
still hold.

The `storage lifetime checker
<../../../Compiler/Frontend/src/semantic/ownership/storage_borrows.co>`_ tracks
the possible targets of each pointer separately from the slot containing
it. Each target records its declaration, scope and caller parameter.
An assignment to a known slot replaces its previous targets. A write
through a conditional address adds the new targets to each possible
destination because any other slot can keep its old value. Conditional
arms and result lists capture each returned address before later writes
can change its source. The `arm checker
<../../../Compiler/Frontend/src/semantic/control_flow/branches/arms.co>`_
checks the `result types and storage lifetime
<../../../Compiler/Frontend/src/semantic/control_flow/branches/results.co>`_
even for an arm that a constant test skips.
`BranchFlow <../../../Compiler/Frontend/src/semantic/control_flow/branches/flow.co>`_
merges facts only from paths that can reach the next statement.

The checker records pointer reads and writes in loops and deferred
blocks. It follows each level of indirection and adds possible targets
until no set grows, then checks the sources of returned addresses. This
is conservative when two branches depend on the same condition. At a
call, the parameter and result types determine how far to follow the
captured argument. See the `storage cases
<../../../Compiler/Tests/Frontend/Semantic/storage-reference-cases.test>`_
and `linked pointer results
<../../../Compiler/Tests/Frontend/Driver/storage-references.test>`_.

At a generic call, the `overload checker
<../../../Compiler/Frontend/src/semantic/expressions/overloads.co>`_ runs
`type inference <../../../Compiler/Frontend/src/semantic/generics/inference.co>`_
separately for each candidate. After selection, `completeTypes
<../../../Compiler/Frontend/src/semantic/expressions/overloads/completion.co>`_
applies any remaining defaults and checks the type arguments against
their bounds. A concrete instance carries its substituted
signature and body facts. The same syntax node can have different types
or call targets in different instances. A separately declared state can
select different members for each class that attaches it. Use the facts
for the instance or attachment being examined. For example, ``value::type``
in a generic function has one syntax node. Each instance records its
receiver type in the facts for its own body context. Lifetime analysis
and lowering read the selection from the body they are processing.
See `generic instance checking <../../../Compiler/Frontend/src/semantic/generics/instances.co>`_
and the `provider specialization test
<../../../Compiler/Tests/Frontend/Driver/generic-specialization.test>`_.

Object lifetime
~~~~~~~~~~~~~~~

The `object lifetime checker
<../../../Compiler/Frontend/src/semantic/ownership/object_lifetime.co>`_
shares one `ObjectContext
<../../../Compiler/Frontend/src/semantic/ownership/objects/context.co>`_
across the paths through a body. It assigns object identities and tracks
the implicit receiver. Each `ObjectPath
<../../../Compiler/Frontend/src/semantic/ownership/objects/paths.co>`_
keeps its own handles and list ownership facts.

A `handle <../../../Compiler/Frontend/src/semantic/ownership/objects/handles.co>`_
links a binding to an object identity. During a `parallel assignment
<../../../Compiler/Frontend/src/semantic/ownership/objects/bindings.co>`_,
the checker reads all sources before updating any bindings. After
``a, b = b, a;``, an earlier copy of ``a`` still refers to the object
now held by ``b``. When branches rejoin, two bindings remain aliases if
they selected the same pair of objects. A deletion is definite only if
every path reaching the join deleted the object.

The checker validates `accesses
<../../../Compiler/Frontend/src/semantic/ownership/objects/access.co>`_
before applying `expression effects
<../../../Compiler/Frontend/src/semantic/ownership/objects/effects.co>`_.
In the `deleted alias test
<../../../Compiler/Tests/Frontend/Semantic/deleted-alias.co>`_,
``list.append(std::move(item))`` transfers ownership to an
`OwningList <../../../Compiler/Frontend/src/semantic/ownership/objects/lists.co>`_.
Calling ``list.clear()`` triggers `cleanup
<../../../Compiler/Frontend/src/semantic/ownership/objects/cleanup.co>`_.
The later read of ``alias.value`` reports ``C3092`` and labels the
``clear`` call as the deletion site.

The checked program
-------------------

`CheckedProgram <../../../Compiler/Frontend/src/semantic/checked_program.co>`_
runs the semantic passes and exposes their results to lowering. It holds
the symbol table, target pointer width and, for an executable, the
`entry point <../../../Compiler/Frontend/src/semantic/checked/entry.co>`_.
Keep the source units alive through lowering.

Ordinary bodies use their symbol IDs. The `instance table
<../../../Compiler/Frontend/src/semantic/checked/instances.co>`_ assigns later
IDs to specializations in discovery order. Each body has its own
`signature <../../../Compiler/Frontend/src/semantic/checked/declarations.co>`_.

The `dispatch code <../../../Compiler/Frontend/src/semantic/checked/dispatch.co>`_
tracks both virtual calls and concrete receivers so either can appear
first. It uses the receiver's `type hierarchy
<../../../Compiler/Frontend/src/semantic/checked/types.co>`_ and
`state selections <../../../Compiler/Frontend/src/semantic/checked/states.co>`_
to find the implementation to specialize.

`evaluateConstant <../../../Compiler/Frontend/src/semantic/constants/evaluation.co>`_
uses the same expression walk for required initializers and speculative
checks. The `ConstantContext
<../../../Compiler/Frontend/src/semantic/constants/evaluation/context.co>`_
pairs the body's checked facts with the source unit that owns its syntax.
When an operand has no known value, the `evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/dispatch.co>`_
returns ``null`` for a speculative check. For required initializers it reports
the innermost failing expression unless a more specific diagnostic already
explains the failure. The `binary evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/binary.co>`_
short-circuits ``&&`` and ``||`` before visiting the right operand. The
`named constants test <../../../Compiler/Tests/Frontend/Driver/named-constants.test>`_
exercises `initializers
<../../../Compiler/Tests/Frontend/Driver/Inputs/constants/main.co>`_
that skip division by zero and a call to a runtime function.

Each program owns a `floating-point evaluator
<../../../Compiler/Frontend/src/semantic/constants/floats.co>`_. Checking and
lowering reuse its native buffer for parsing, limits, arithmetic and
conversions. During parsing, one reservation holds the normalized ASCII
spelling, its terminating zero and any custom-width result. The result
occupies the first bytes, up to 8,192 for a 65,536-bit value. The
`decimal converter <Backend.rst#decimal-conversion>`_ can reread the
spelling while refining a rounding decision. Copy each saved result
into the constant's own ``FloatValue.bits`` array before the next operation
overwrites the buffer. The `compiler contract test
<../../../Compiler/Tests/Frontend/Driver/compiler-contracts.co>`_ reads a
saved sum after a resize, a failed conversion and evaluator destruction.

The `fact table <../../../Compiler/Frontend/src/semantic/checked/facts.co>`_
indexes each ``Fact`` by body context and ``NodeId`` so different instances
can share the same syntax. A repeated check updates the expression result
for that site. Calls and local uses retain their first resolution.
The index also records whether the object was known to be live at that
read. The underlying arrays keep discovery order for passes that visit
all records. The
`body facts test <../../../Compiler/Tests/Frontend/Driver/body-facts.co>`_
exercises a shared call and a narrowed read at several concrete types.

``ExpressionInfo`` describes ordered results and whether evaluation
can fall through. A ``void`` call can continue with no value, while
``std::exit(7)`` has no continuing path. The checker records termination
from the intrinsic on the selected declaration. Body facts also record the target of
a loop jump, the operation chosen for a ``for``, and any receiver checks
needed after evaluating arguments or an assignment's right-hand side.
These distinctions determine which side effects can reach the next
operation. See the `compile-time condition checks
<../../../Compiler/Frontend/src/semantic/checked/constants.co>`_ and the
`body-checking tests <../../../Compiler/Tests/Frontend/Semantic/body-overload.co>`_.

Resolving types
~~~~~~~~~~~~~~~

`ResolvedType <../../../Compiler/Frontend/src/semantic/types/resolved_type.co>`_
pairs a compact spelling with the symbol that declares a nominal type.
Builtins have symbol zero. `sameType
<../../../Compiler/Frontend/src/semantic/types/compatibility.co>`_ compares
the spellings. When both types carry a symbol, the symbols must also match.

`resolveType <../../../Compiler/Frontend/src/semantic/types/resolution.co>`_
resolves each written type argument in the caller's scope. The
`parameter checker <../../../Compiler/Frontend/src/semantic/types/parameters.co>`_
uses the declaration to count required and defaulted parameters.
The `primitive type checker
<../../../Compiler/Frontend/src/semantic/types/primitives.co>`_ validates
numeric widths and normalizes ``int<32>`` and ``float<32>`` to ``int`` and
``float``. See the `maximum width test
<../../../Compiler/Tests/Frontend/Driver/maximum-float.co>`_.

The `array helpers <../../../Compiler/Frontend/src/semantic/types/arrays.co>`_
read dimensions from the outside in. In ``int[3]?[2]``, the outer array
has three rows. Calling ``element()`` gives ``int[2]?``, so the row can
be absent. Calling ``withOuterArray(3)`` on that row type restores the
original spelling. See the `nullable array row tests
<../../../Compiler/Tests/Frontend/Driver/nullable-array-rows.test>`_.

Checking expressions
~~~~~~~~~~~~~~~~~~~~

The `expression checker
<../../../Compiler/Frontend/src/semantic/expressions/expressions.co>`_
exposes ``expression`` for an ordered list of results and ``scalar`` for
a single value. Both use the same `dispatcher
<../../../Compiler/Frontend/src/semantic/expressions/checking.co>`_
to select a check by node kind. If narrowing changes the type seen
by a read, ``expression`` records both the narrowed type and the
original storage type.

For an unqualified name, `name lookup
<../../../Compiler/Frontend/src/semantic/expressions/names.co>`_ checks
``self`` and local bindings first. In a parameter default, the
`local binding checker
<../../../Compiler/Frontend/src/semantic/expressions/locals.co>`_
allows references to earlier parameters. The current parameter and
later parameters still hide outer declarations with the same name.
See the `parameter default cases
<../../../Compiler/Tests/Frontend/Semantic/value-semantics-cases.test>`_.

The `array literal checker
<../../../Compiler/Frontend/src/semantic/expressions/arrays.co>`_
looks for an element type before evaluating the elements in source
order. In ``[[1], [2, n]]`` with ``n`` of type ``int<64>``, the second
row supplies the type ``int<64>[2]``. The checker reports the length
mismatch at ``[1]``. See the `array diagnostics
<../../../Compiler/Tests/Frontend/Semantic/diagnostic-output.test>`_.
For a `struct literal
<../../../Compiler/Frontend/src/semantic/expressions/literals.co>`_,
each field's declared type supplies the hint for that position.
See the `array of structs tests
<../../../Compiler/Tests/Frontend/Driver/array-of-structs.test>`_.

Resolving overloads
~~~~~~~~~~~~~~~~~~~

`CallCandidates <../../../Compiler/Frontend/src/semantic/expressions/arguments.co>`_
holds the declarations under consideration at a call site. Each
`OverloadCandidate <../../../Compiler/Frontend/src/semantic/expressions/overloads/candidates.co>`_
describes one declaration. For ``Cell::new(28)``, the constructor
supplies the parameters and ``Cell`` supplies the generic scope.
See the `constructor inference test
<../../../Compiler/Tests/Frontend/Driver/constructor-inference.co>`_.

For an ordinary variadic parameter, the `matcher
<../../../Compiler/Frontend/src/semantic/expressions/overloads/matching.co>`_
first tries to bind a single array directly. If it retries by collecting
the trailing arguments into an array, it starts with fresh type arguments.
`Argument inference
<../../../Compiler/Frontend/src/semantic/expressions/overloads/inference.co>`_
uses typed arguments before literals. For a call such as ``take(read())``,
the `nested call checker
<../../../Compiler/Frontend/src/semantic/expressions/overloads/nested_calls.co>`_
can try each parameter type as the expected result of ``read()`` without
specializing it. See the `generic inference cases
<../../../Compiler/Tests/Frontend/Semantic/generic-instances-cases.test>`_.

Each successful ``Match`` records the argument mapping, inferred types,
variadic collection slot and `conversion score
<../../../Compiler/Frontend/src/semantic/expressions/overloads/conversions.co>`_.
`Overload selection
<../../../Compiler/Frontend/src/semantic/expressions/overloads/selection.co>`_
prefers direct binding, then ordinary variadic collection, then
`console formatting
<../../../Compiler/Frontend/src/semantic/expressions/overloads/console.co>`_.
Within each group, a lower score wins. Fewer omitted defaults break
a tie only when the supplied arguments have the same parameter types.
See the `variadic call test
<../../../Compiler/Tests/Frontend/Driver/variadic-parameters.test>`_.

Checking binary operators
~~~~~~~~~~~~~~~~~~~~~~~~~

The `binary checker <../../../Compiler/Frontend/src/semantic/operators/binary.co>`_
keeps the operator and both operand IDs in a `BinarySite
<../../../Compiler/Frontend/src/semantic/operators/operands.co>`_. It can
infer a `type hint <../../../Compiler/Frontend/src/semantic/operators/hints.co>`_
from the other operand's declaration before checking that operand.
For example, in ``2 is saved``, a local ``Range<int>`` supplies the type
of ``2``. If the literal gets its width from a call that returns a range,
`RangePeer <../../../Compiler/Frontend/src/semantic/operators/ranges.co>`_
saves the result for the `membership checker
<../../../Compiler/Frontend/src/semantic/operators/membership.co>`_.
This keeps the checker from applying the call's effects twice.
See the `range membership test
<../../../Compiler/Tests/Frontend/Driver/range-is-membership.co>`_.

For ``&&``, ``||`` and ``?:``, the `short-circuit checks
<../../../Compiler/Frontend/src/semantic/operators/short_circuit.co>`_
track which writes and jumps can reach the next expression.
When both operands are available for ordinary binary dispatch,
``BinaryOperands`` pairs their types with the source site and the left
operand's type hint. If overload selection needs a conversion on
both sides, each selector sees the original type of its peer. The
`operator context test <../../../Compiler/Tests/Frontend/Driver/operator-context-values.co>`_
checks conversion order and counts calls to a fallback.

Checking pipelines
~~~~~~~~~~~~~~~~~~

In ``next(cursor) |> pair(next(cursor), _)`` the two calls to ``next``
must stay in source order. The `stage parser
<../../../Compiler/Frontend/src/parser/subs/pipeline_parser.co>`_ keeps
the first call as child 0 of a ``PipelineExpression``. Child 1 is the
ordinary call to ``pair``. Its last argument is a ``PipelineInput`` leaf
at the written underscore. These separate spans let a diagnostic point
to both ends of a type mismatch. See the `pipeline tree
<../../../Compiler/Tests/Frontend/Parser/pipeline.co>`_ and
`placeholder diagnostics <../../../Compiler/Tests/Frontend/Parser/pipeline-errors.test>`_.

After an input, ``{`` followed by ``|>`` starts a braced pipeline at the
same precedence as ``|>``. Both spellings produce one ``PipelineExpression``
per stage. The final node spans the closing brace, while its second
child ends at the stage itself. The token immediately before that
child's ``firstToken`` is the corresponding ``|>`` in either spelling.

The parser opens a new placeholder scope for each right operand and
restores the enclosing scope after a nested stage. ``SourceUnit.callInput``
inspects the immediate receiver and arguments of a call. It unwraps a
named argument or a state qualifier to find the placeholder's child
index. For a match, ``matchOperand`` unwraps an optional ``MatchSubject``.

The `argument checker
<../../../Compiler/Frontend/src/semantic/expressions/calls/operands.co>`_
can use the destination and parameter types to check the input before
any arguments written to the left of ``_``. For a method,
`pipelineHint <../../../Compiler/Frontend/src/semantic/expressions/call_hints.co>`_
can obtain a parameter type from a unique signature without evaluating
the receiver. It follows declared method results, indexed elements
and conditional arms with a common type. Array methods use the same
element and ``usize`` parameter types as ordinary calls.

The `pipeline checker
<../../../Compiler/Frontend/src/semantic/expressions/pipeline.co>`_ uses
``capturePipelineInput`` to check for one result and record a local
reference from the placeholder to the input in the current body.
Visiting the argument then reads its saved type. For a generic array
parameter, inspect the original literal for element types. If a later
argument fixes the type of ``[]``, record the concrete type on the
placeholder, any enclosing groups and the literal itself. Lowering
needs that type before it visits the stage.

When the input transfers control, the checker saves the flow at that
exit and still checks the receiver and arguments. It then restores the
saved flow so unreachable writes and jumps cannot affect another path.
For example, a ``break`` in an argument after a returning input cannot
provide a way out of a loop. See the `control flow tests
<../../../Compiler/Tests/Frontend/Driver/pipeline-flow.co>`_.

Use ``CheckedProgram.valueSource`` to trace identity and ownership.
For instance, a constructor passed through ``_`` still supplies an
owner. The placeholder itself has no storage to lend to a reference
parameter. A pointer value retains its original lifetime. The
`pipeline evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/branches.co>`_
saves the input as a ``ConstantArgument`` keyed by the same source node
for the duration of the stage. See the `pipeline checking cases
<../../../Compiler/Tests/Frontend/Semantic/pipeline.test>`_ and
`Lowering pipelines <Backend.rst#lowering-pipelines>`_.

Checking bit slices
~~~~~~~~~~~~~~~~~~~

In ``words[i][7..4]``, the parser builds two ``IndexExpression`` nodes.
The outer selector is a ``BinaryExpression`` with operator ``..`` and a
source span for each endpoint. See the
`bit slice parse tree <../../../Compiler/Tests/Frontend/Parser/bit-slicing.co>`_.
The `subscript checker <../../../Compiler/Frontend/src/semantic/expressions/access.co>`_
resolves the base first. The inner access checks an array index. The
outer access selects bits because the element is a number. An overloaded
indexer still receives an ordinary range.

`checkBitSlice <../../../Compiler/Frontend/src/semantic/operators/bit_slices.co>`_
checks each endpoint independently. It calls ``evaluateConstant`` without
using facts about mutable locals. It compares the integer digits with
the width limit before narrowing to a host index. The endpoints can
have different integer types. No ``Range<T>`` is needed. An invalid
endpoint, reversed pair or ``..=`` selector gives ``C3039``. See the
`diagnostic spans <../../../Compiler/Tests/Diagnostics/bit-slicing.test>`_.

The checker records a `BitSlice
<../../../Compiler/Frontend/src/semantic/checked/operators.co>`_ for the current
body and node. It holds the base node, effective source width, low bit
and result width.
The result type is ``unsigned int<K>``, where ``K = hi - lo + 1``. An open
numeric generic has ``sourceWidth`` zero. Each concrete instance checks the
indices again against its own width. The
`bit slice evaluator
<../../../Compiler/Frontend/src/semantic/constants/evaluation/access.co>`_
uses the same record to extract bits from the integer representation
or the saved floating-point encoding.

For a write, the `assignment checker
<../../../Compiler/Frontend/src/semantic/statements/assignments.co>`_ uses the slice
width to type a literal and checks the base for writable storage.
The slice itself has no address. After checking the right side,
``sliceCandidate`` reconstructs the whole number when enough bits are
known. A partial write can use only facts still valid at that point.
A known violation of a binding constraint gives ``C3144``. Otherwise
the ordinary store checks still apply. See the
`bit slice cases <../../../Compiler/Tests/Frontend/Semantic/bit-slicing-cases.test>`_
and `Lowering bit slices <Backend.rst#lowering-bit-slices>`_.

Library intrinsics
------------------

A library declaration can bind to a compiler operation using a body such
as ``= intrinsic "text.utf8.decode"``. Registration checks the component
path under the configured standard library root, the enclosing ``std``
namespace, and the declaration's kind and signature.
Copying the spelling into an application does not register a new intrinsic.
See `Lowering a checked program <Backend.rst>`_ for the operations the
backend emits.

The checker loads ``std/numeric.co`` and ``std/primitive.co``
independently when they exist under the selected standard-library root. The
first module supplies members for integer and floating-point receivers.
The second binds ``primitive.string``, ``primitive.char``, and ``primitive.bool``.
Member lookup binds each declaration's implicit ``self`` type parameter
to the receiver's resolved type. The generic instance key carries that type
through body checking and native code generation. A primitive method or
formatter is available only when its backing declaration supplies that
member. See the
`numeric declarations <../../../Compiler/Stdlib/StandardLibrary/src/std/numeric.co>`_
and `text and boolean declarations <../../../Compiler/Stdlib/StandardLibrary/src/std/primitive.co>`_.

Each ``CheckedProgram`` owns one `method handler per primitive family
<../../../Compiler/Frontend/src/semantic/primitives/primitive_methods.co>`_. The
`numeric handlers <../../../Compiler/Frontend/src/semantic/primitives/numeric_methods.co>`_
share the signatures of ``abs``, ``signum`` and ``clamp`` across widths.
``IntegerMethods`` and ``FloatMethods`` override ``check`` to diagnose invalid
constant operands at the call site. The `text and boolean handlers
<../../../Compiler/Frontend/src/semantic/primitives/text_methods.co>`_ describe their
signatures, including both separator types for ``split``.

When a library adds an overload with a different signature, the checker
resolves the call before applying any primitive method checks.
For example, the `numeric method test
<../../../Compiler/Tests/Frontend/Driver/numeric-methods.test>`_ adds
``toStringRadix(string text)``. That overload accepts ``text = "ok"``,
while ``toStringRadix(int radix)`` requires a positional argument and
rejects the constant ``36 + 1``.

Numeric range expressions use the public ``std::Range<T>`` struct from the
configured `range module <../../../Compiler/Stdlib/StandardLibrary/src/std/range.co>`_.
The checker recognizes that declaration by identity for range membership
and iteration. It verifies the types and order of the fields that native
range operations read.

``using std::console;`` loads
`std/console.co <../../../Compiler/Stdlib/StandardLibrary/src/std/console.co>`_.
Calls to the imported functions use ordinary lexical lookup. The checker diagnoses an
unprintable argument at the call site and specializes the generic body
with the inferred payload type. The console module binds its I/O
intrinsics to the runtime's UTF-8 writes and prompted line reads.

The `format checker <../../../Compiler/Frontend/src/semantic/expressions/format.co>`_
recognizes the standard library's ``format`` declaration and its private
renderer together. For mixed fields and inferred primitive arguments,
it records a ``FormatCall`` with operands in source order, the pattern's
position and the specialized renderers. A stored array supplies a single
renderer for its elements. The checker validates constant patterns and
known lengths. The `backend writer <Backend.rst#strings-and-arrays>`_
checks the runtime pattern and length before rendering. Explicit type
arguments and homogeneous aggregate values keep the ordinary variadic
call rules for conversion and ownership.
