// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <ast/expr/member_call_expression.hpp>
#include <ast/stmt/do_while_statement.hpp>
#include <ast/stmt/while_statement.hpp>

#include "ast/decl/declarations.hpp"
#include "ast/expr/expression.hpp"
#include "ast/expr/expressions.hpp"
#include "ast/stmt/loop_control.hpp"
#include "ast/stmt/statement.hpp"
#include "ast/stmt/statements.hpp"
#include "cde/diagnostic_code.hpp"
#include "checked_program_test.hpp"
#include "gtest/gtest.h"
#include "semantic/checked_program.hpp"
#include "semantic/symbol_table.hpp"
#include "token/token.hpp"

namespace cloth::test {
	namespace {

		using Code                 = cde::DiagnosticCode;
		const std::string S_ITEM   = "pub typedef<class> Item (pub def<int> value) { pub Item() : (1) {} }\n";
		const std::string S_PLAYER = R"(typedef<class> Player(int id) {
    pub Player() : (0) {}
    pub state<int> ::run(int n ?: 1);
    pub default state<void> Ready { mt<int> run(int n) = n; }
    pub state<void> Stopped {}
}
fn<int> restore(Player p) { p -> Ready; return 4; }
)";

		const std::string S_EMPTY_PLAYER = R"(typedef<class> Player(pub def<int> id) {
    pub Player() : (0) {}
    pub Player(bool playing) : (1) { if (playing) self -> Playing(null); }
    pub state<int> ::read(int n ?: 1);
    pub state<int> ::withDefault(Player other, int n ?: start(other));
    pub state<int?> Playing {
        mt<int> read(int n) = state ?: n;
        mt<int> withDefault(Player other, int n) = n;
    }
    pub state<void> Paused;
    pub state<void> Starting { init { self -> Playing(null); } }
}
fn<int> start(Player p) { p -> Playing(null); return 1; }
)";

		const BlockBody &body (const Symbol &symbol) {
			return std::get<BlockBody>(std::get<const CallableSignature *>(symbol.declaration)->executableBody()->value);
		}

		const BlockBody &body (const CheckedProgram &program, const char *name) {
			return body(program.units.front()->getGlobals().at(name).front());
		}

		const MemberCallExpression &firstDestructorCall (const Symbol &type) {
			const Symbol &sym_destructor = type.members.at(std::string(toString(OTilde)) + type.name.getLexeme()).front();
			const auto   &es_first       = dynamic_cast<const ExpressionStatement &>(*body(sym_destructor).statements.front());
			return dynamic_cast<const MemberCallExpression &>(*es_first.expression);
		}

		const Expression &returned (const StatementPtr &stmt) {
			return *dynamic_cast<const ReturnStatement &>(*stmt).value;
		}

		TEST (SemanticFlow, TracksDeletionThroughAliasesAndContinuingBranches) {
			for (const char *s_body :
			     { "def alias = item; item::delete; return alias.value;", "if (flag) { item::delete; } else { item::delete; } return item.value;",
			       "if (flag) return 0; item::delete; return item.value;", "Item? alias = item; item::delete; alias::delete; return 0;",
			       "def a, b = item; a::delete; return b.value;", "def a, b = item, other; a, b = b, a; item::delete; return b.value;",
			       "if (flag) { item::delete; } else { item = other; item::delete; } return item.value;",
			       "do { item::delete; break; } while (true); return item.value;", "do { item::delete; continue; } while (false); return item.value;",
			       "if (true == -9) item::delete; return item.value;" }) {
				expectError(S_ITEM + "fn<int> test(Item item, Item other, bool flag) { " + s_body + " }", Code::DeletedClassAccess);
			}
			const CheckedProgram cp_program = checkSource(S_ITEM + R"(fn<int> split(Item item, bool flag) {
    if (flag) item::delete;
    return item.value;
}
fn<int> fresh() {
    def item = Item::new();
    return item.value;
}
fn<int> skippedDelete() {
    def item = Item::new();
    if (false == 1) item::delete;
    return item.value;
}
fn<int> replace(Item item, Item other) {
    def alias = item;
    item::delete;
    alias = other;
    return alias.value;
}
)");
			EXPECT_TRUE(cp_program.expressions.at(&returned(body(cp_program, "split").statements.back())).receiverChecks.atAccess);
			EXPECT_FALSE(cp_program.expressions.at(&returned(body(cp_program, "fresh").statements.back())).receiverChecks.atAccess);
			EXPECT_FALSE(cp_program.expressions.at(&returned(body(cp_program, "skippedDelete").statements.back())).receiverChecks.atAccess);
			EXPECT_TRUE(cp_program.expressions.at(&returned(body(cp_program, "replace").statements.back())).receiverChecks.atAccess);
		}

		TEST (SemanticFlow, RecordsDistinctLoopExitsAndPresenceAtTheTrailingTest) {
			const CheckedProgram cp_program = checkSource(R"(fn<int> test(bool leave, bool? flag) {
    do {
        if (leave) { flag = false; break; }
        flag = true;
        continue;
    } while (flag);
    if (flag) return 1;
    return 2;
}
fn<int> outer() {
    while (true) { do continue; while (if (true) { break; } else { false; }); }
    return 0;
}
fn<int> stops(bool again) { do return 3; while (again); }
)");
			const auto          &dw_loop    = dynamic_cast<const DoWhileStatement &>(*body(cp_program, "test").statements.front());
			EXPECT_EQ(cp_program.expressions.at(dw_loop.condition.get()).types, ResultTypes{ ResolvedType(KBoolean) });
			const auto &lj_continue = dynamic_cast<const LoopJumpStatement &>(*dw_loop.body.statements.back());
			EXPECT_EQ(cp_program.jumpTargets.at(&lj_continue), dw_loop.loopTarget.get());
			EXPECT_TRUE(cp_program.controlFlow.at(&lj_continue).continues.contains(dw_loop.loopTarget.get()));
			EXPECT_FALSE(cp_program.controlFlow.at(&lj_continue).fallsThrough);
			EXPECT_TRUE(cp_program.controlFlow.at(&dw_loop).fallsThrough);
			EXPECT_TRUE(cp_program.controlFlow.at(&dw_loop).breaks.empty());
			const auto        &ws_outer = dynamic_cast<const WhileStatement &>(*body(cp_program, "outer").statements.front());
			const ControlFlow &cf_inner = cp_program.controlFlow.at(ws_outer.body.statements.front().get());
			EXPECT_TRUE(cf_inner.breaks.contains(ws_outer.loopTarget.get()));
			const ControlFlow &cf_return = cp_program.controlFlow.at(body(cp_program, "stops").statements.front().get());
			EXPECT_TRUE(cf_return.canReturn);
			EXPECT_FALSE(cf_return.fallsThrough);
		}

		TEST (SemanticFlow, JoinsBreakContinueAndZeroTripPathsAtTheCorrectPoint) {
			for (const char *s_source : { "fn<int> test(int? v) { do { v = 1; continue; v = null; } while (false); return v; }",
			                              "fn<int> test(bool skip, int? v) { do { if (skip) { v = 2; break; } v = 1; } while (false); return v; }",
			                              "fn<int> test(int? v) { do {} while (v == null); return v; }",
			                              "fn<int> test(int? v) { if (v == null) return 0; do { def n = v + 1; v = null; break; } while (true); return 0; }",
			                              "fn<int> test() { do { continue; break; } while (!false); }",
			                              "fn<int> test() { while (true) { do break; while (if (true) { break; } else { false; }); } }" }) {
				SCOPED_TRACE(s_source);
				EXPECT_NO_THROW(checkSource(s_source));
			}
			expectError("fn test(bool skip, bool? flag) { do { if (skip) continue; flag = true; } while (flag); }", Code::NonBooleanCondition);
			expectError("fn<int> f(int? v) { while (false) v = 2; return v; }", Code::ReturnType);
			expectError("fn<int> f(bool skip, int? v) { do { if (skip) break; v = 1; } while (v == null); return v; }", Code::ReturnType);
			expectError("fn f(int? v) { if (v != null) { do { def a = v+1; v = null; } while (true); } }", Code::NullablePayloadAccess);
			expectError("fn<int> f() { while (true) { do continue; while (if (true) { break; } else { false; }); } }", Code::MissingReturn);
		}

		TEST (SemanticFlow, ChecksLoopReadsAgainstWritesEvenOnUnreachablePaths) {
			const std::string s_start = "fn f(bool? flag, bool? other) { if (flag != null) { ";
			const std::string s_read  = "bool plain = flag;";
			for (const char *s_write : { "do flag = null; while (false);", "if (false) flag = true;", "break; flag = null;", "flag, other = null, null;",
			                             "bool clear = { flag = null; return true; }; clear;" }) {
				SCOPED_TRACE(s_write);
				expectError(s_start + "while (false) { " + s_read + " " + s_write + " } } }", Code::TypeMismatch);
				expectError(s_start + "while (false) { " + s_write + " } " + s_read + " } }", Code::TypeMismatch);
			}
			for (const char *s_write : { "other = null;", "if (true) { bool? flag = null; flag = null; }", "bool clear = { flag = null; return true; };" }) {
				SCOPED_TRACE(s_write);
				EXPECT_NO_THROW(checkSource(s_start + "while (false) { " + s_read + " " + s_write + " } " + s_read + " } }"));
			}
			const std::string s_cells = "typedef<struct> Cell { pub bool? flag; }\nfn f(Cell[] cells, usize i) { if (cells[0].flag != null) { ";
			expectError(s_cells + "while (false) { bool plain = cells[0].flag; cells[i].flag = null; } } }", Code::TypeMismatch);
			EXPECT_NO_THROW(checkSource(s_cells + "while (false) { bool plain = cells[0].flag; cells[1].flag = null; } } }"));
			expectError("fn f(bool? flag) { Range<int> clear = { flag = null; return 1..3; }; if (flag != null) { "
			            "while (false) { bool plain = flag; bool member = 1 is clear; } } }",
			            Code::TypeMismatch, STANDARD_LIBRARY);
			const std::string s_do = s_start + "do { " + s_read + " def bad = true + false; flag = null; ";
			expectError(s_do + "continue; } while (!true); } }", Code::BinaryOperands);
			expectError(s_do + "break; } while (true); } }", Code::BinaryOperands);
			expectError(s_do + "continue; } while (true); } }", Code::TypeMismatch);
			expectError("typedef<class> Gate { pub operator &&(bool rhs) -> bool = true; }\n"
			            "fn f(Gate gate, bool? flag) { if (flag != null) { do { bool plain = flag; flag = true; } while (gate && false); } }",
			            Code::TypeMismatch);
		}

		TEST (SemanticFlow, RequiresPresenceForBuiltinPostfixUpdates) {
			for (const char *s_operator : { "++", "--" }) {
				SCOPED_TRACE(s_operator);
				const std::string s_update = std::string("n") + s_operator;
				expectError("fn f(int? n) { " + s_update + "; }", Code::NullablePayloadAccess);
				expectError("fn f(int? n) { if (n != null) { while (false) { " + s_update + "; } } }", Code::NullablePayloadAccess);
				expectError("fn f(int?[] items) { items[0]" + std::string(s_operator) + "; }", Code::NullablePayloadAccess);
				EXPECT_NO_THROW(checkSource("fn f(int? n) { while (n != null) { " + s_update + "; break; } }"));
				EXPECT_NO_THROW(checkSource("fn f(int? n) { if (n != null) { do { " + s_update + "; break; } while (true); } }"));
			}
			expectError("fn f(bool? flag) { if (flag != null) { while (false && flag) flag = null; } }", Code::NullablePayloadAccess);
			const CheckedProgram cp_program = checkSource("fn f(int? n) { if (n == null) return; n++; }");
			const auto          &us_update  = dynamic_cast<const UpdateStatement &>(*body(cp_program, "f").statements.back());
			EXPECT_EQ(cp_program.expressions.at(us_update.target.get()).types, ResultTypes{ ResolvedType(KInteger) });
		}

		TEST (SemanticFlow, RecordsLoopOverloadsAndGuardsSeparatelyFromReachableExits) {
			const CheckedProgram cp_program = checkSource(R"(fn<bool> pick(bool? value) = true;
fn<int> pick(bool value) = 1;
fn test(bool? flag) {
    if (flag == null) return;
    while (false) { bool before = pick(flag); flag = null; return; }
    bool after = pick(flag);
}
fn guarded(bool? flag) { while (flag != null && false) { int present = pick(flag); flag = null; return; } }
fn once(bool? flag) { if (flag == null) return; do { int present = pick(flag); flag = null; break; } while (true); }
fn repeats(bool? flag, bool again) { if (flag == null) return; do { bool before = pick(flag); flag = true; } while (again); }
)");
			const BlockBody     &bb_test    = body(cp_program, "test");
			const auto          &ws_never   = dynamic_cast<const WhileStatement &>(*bb_test.statements.at(1));
			const auto          &ws_guard   = dynamic_cast<const WhileStatement &>(*body(cp_program, "guarded").statements.front());
			const auto          &ds_once    = dynamic_cast<const DoWhileStatement &>(*body(cp_program, "once").statements.back());
			const auto          &ds_repeats = dynamic_cast<const DoWhileStatement &>(*body(cp_program, "repeats").statements.back());
			const std::function<void(const StatementPtr &, bool)> fn_checkCall = [&] (const StatementPtr &statement, bool nullable) {
				const auto           &bd_local = dynamic_cast<const BindingDeclaration &>(*statement);
				const auto           &ce_call  = dynamic_cast<const CallExpression &>(*bd_local.initializer);
				const ExpressionInfo &ei_call  = cp_program.expressions.at(&ce_call);
				ASSERT_NE(ei_call.argumentContract, nullptr);
				EXPECT_EQ(cp_program.declarations.at(ei_call.argumentContract).parameters.front().nullable(), nullable);
				EXPECT_EQ(cp_program.expressions.at(ce_call.suppliedArguments.front().expression.get()).types.front().nullable(), nullable);
			};
			fn_checkCall(ws_never.body.statements.front(), true);
			fn_checkCall(bb_test.statements.back(), true);
			fn_checkCall(ws_guard.body.statements.front(), false);
			fn_checkCall(ds_once.body.statements.front(), false);
			fn_checkCall(ds_repeats.body.statements.front(), true);
			EXPECT_TRUE(cp_program.controlFlow.at(&ws_never).fallsThrough);
			EXPECT_FALSE(cp_program.controlFlow.at(&ws_never).canReturn);
			EXPECT_TRUE(cp_program.controlFlow.at(ws_never.body.statements.back().get()).canReturn);
			EXPECT_FALSE(cp_program.controlFlow.at(&ws_guard).canReturn);
		}

		TEST (SemanticFlow, UsesBindingAndFieldIdentityAndInvalidatesResolvedWrites) {
			const std::string s_fields = "typedef<class> Box (pub def<int?> value) {}\nfn touch(Box b) { b.value = null; }\n";
			EXPECT_NO_THROW(checkSource(s_fields + "fn<int> f(Box b) { if (b.value == null) return 0; return b.value + 1; }"));
			expectError(s_fields + "fn<int> f(Box b, Box alias) { if (b.value == null) return 0; alias.value = null; return b.value + 1; }",
			            Code::NullablePayloadAccess);
			expectError(s_fields + "fn<int> f(Box b) { if (b.value == null) return 0; touch(b); return b.value; }", Code::ReturnType);
			EXPECT_NO_THROW(checkSource("fn f(bool flag, int? value) { if (value != null) { if (flag) { int? value = null; } def v = value + 1; } }"));
			expectError("fn<int> f(int? value) { int clear = { value = null; return 1; }; if (value != null) { clear; return value; } return 0; }",
			            Code::ReturnType);
			EXPECT_NO_THROW(checkSource("typedef<class> Base(int seed) { pub Base() : (0) {} }\ntypedef<class> Child : Base { pub mt<int> read() = 1; }\n"
			                            "fn<int> test(Base? value) { if (value is Child) return value.read(); return 0; }"));
		}

		TEST (SemanticFlow, BuiltInTypeTestsProvePresenceOnlyForNonNullableTargets) {
			EXPECT_NO_THROW(checkSource("fn<int> f(int? x) { if (x is int) return x; return 7; }"));
			EXPECT_NO_THROW(checkSource("fn<int> f(int? x) { if (x is Number) return x; return 7; }", {}, STANDARD_LIBRARY));
			expectError("fn<int> f(int? x) { if (x is int?) return x; return 7; }", Code::ReturnType);
			expectError("fn<int> f<T>(int? x) { if (x is T) return x; return 7; }", Code::ReturnType);
			expectError("fn<int> f(int? x) { if (x is int) return 7; return x; }", Code::ReturnType);
			expectError("typedef<class> Other { pub mt<int> read() = 1; } typedef<class> Matcher { pub operator<Other> is() = true; } "
			            "fn<int> f(Matcher x) { if (x is Other) return x.read(); return 0; }",
			            Code::UnknownMember);
		}

		TEST (SemanticFlow, NarrowsNumberBindingsOnlyWhileTheClassTestHolds) {
			const std::string source = "typedef<class> Amount(pub int n) : Number {} ";
			EXPECT_NO_THROW(checkSource(source + "fn<int> f(Number? x) = if (x is Amount) x.n else 0;", {}, STANDARD_LIBRARY));
			expectError(source + "fn<int> f(Number x) { if (x is Amount) { x = 42; return x.n; } return 0; }", Code::UnknownMember, STANDARD_LIBRARY);
			expectError(source + "fn<int> f(Number x) { if (x is Amount) return 0; return x.n; }", Code::UnknownMember, STANDARD_LIBRARY);
			expectError(source + "fn<int> f(Number? x) = if (x is Amount?) x.n else 0;", Code::NullablePayloadAccess, STANDARD_LIBRARY);
		}

		TEST (SemanticFlow, TypeTestPresenceRequiresStableAndUnchangedStorage) {
			const std::string start = "fn<int> f(int?[] a, usize i) { if (!(a[0] is int)) return 0; ";
			EXPECT_NO_THROW(checkSource(start + "a[1] = null; return a[0]; }"));
			expectError(start + "a[i] = null; return a[0]; }", Code::ReturnType);
			expectError("fn<int> f(int?[] a, usize i) { if (a[i] is int) return a[i]; return 0; }", Code::ReturnType);
			expectError("fn<int> f(int? x) { if (x is int) { x = null; return x; } return 0; }", Code::ReturnType);
			expectError("fn<int> f(int? x) { int? read = { return x; }; if (read is int) return read; return 0; }", Code::ReturnType);
		}

		TEST (SemanticFlow, JoinsInterfaceContractsAndKeepsTheDeclaredMetadataType) {
			const std::string    s_views    = R"(typedef<interface> Read<T> { pub mt<T> read(); }
typedef<interface> Left : Read<int> {}
typedef<interface> Right : Read<int> {}
typedef<interface> Tag { pub mt<int> tag(); }
)";
			const CheckedProgram cp_program = checkSource(s_views + R"(fn<int> test(Object? x) {
    if (x is Left || x is Right) {
        def descriptor = x::type;
        return x.read();
    }
    return 0;
})");
			const auto          &ie_branch =
			    dynamic_cast<const IfExpression &>(*dynamic_cast<const ExpressionStatement &>(*body(cp_program, "test").statements.front()).expression);
			const std::vector<StatementPtr> &v_statements = ie_branch.branches.front().statements;
			const auto                      &bd_metadata  = dynamic_cast<const BindingDeclaration &>(*v_statements.front());
			const SymbolScope               &ss_globals   = cp_program.units.front()->getGlobals();
			const ResolvedType              &rt_declared  = cp_program.declarations.at(&ss_globals.at("test").front()).parameters.front();
			EXPECT_EQ(cp_program.expressions.at(bd_metadata.initializer.get()).representedType, rt_declared);
			const ExpressionInfo &ei_read = cp_program.expressions.at(&returned(v_statements.back()));
			ASSERT_TRUE(ei_read.dispatch);
			EXPECT_EQ(ei_read.dispatch->kind, DispatchKind::Interface);
			EXPECT_EQ(ei_read.dispatch->receiver.declaration, &ss_globals.at("Read").front());
			EXPECT_EQ(ei_read.dispatch->receiver.arguments(), ResultTypes{ ResolvedType(KInteger) });
			expectError(s_views + "fn f(Object? x) { if (x is Left || x is Tag) x.read(); }", Code::UnknownMember);
			expectError(s_views + "fn f(Object? x, Object? other) { if (x is Left || x is Right) { x = other; x.read(); } }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(
			    checkSource("typedef<class> C { pub operator ::type() -> int = 3; }\nfn<int> f(Object? x) { if (x is C) return x::type; return 0; }"));
			EXPECT_NO_THROW(checkSource(s_views + R"(typedef<class> Holder {
    pub state<int> ::run();
    pub default state<void> Idle { mt<int> run() = 0; }
    pub state<Object?> Active { mt<int> run() { if (state is Left || state is Right) return state.read(); return 0; } }
})"));
		}

		TEST (SemanticFlow, KeepsIndexedFieldProofsOnlyForStableStorage) {
			const std::string s_cell  = "typedef<struct> Cell { pub int[]? rows, pub bool flag; }\n";
			const std::string s_start = s_cell + "fn f(Cell[][] a, Cell cell, usize i) { if (a[0][0].rows != null) { ";
			const std::string s_read  = "; a[0][0].rows.append(1); } }";
			for (const char *s_write : { "a[0][1] = cell", "a[i][1] = cell", "a[0][i].flag = false", "a.reserve(8)" })
				EXPECT_NO_THROW(checkSource(s_start + s_write + s_read)) << s_write;
			for (const char *s_write : { "a[0][0] = cell", "a[i][0] = cell", "a[0][i].rows = null", "a.clear()" })
				expectError(s_start + s_write + s_read, Code::NullablePayloadAccess);
			expectError(s_cell + "fn f(Cell[] a, usize i) { if (a[i].rows != null) a[i].rows.append(1); }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(s_cell + "fn f(Cell[] a) { a[0].rows = [1]; a[0].rows.append(1); }"));
			expectError(s_cell + "fn f(Cell[] a, int[]? next) { a[0].rows = next; a[0].rows.append(1); }", Code::NullablePayloadAccess);
			expectError("fn f(int[]?[] a) { if (a[0] != null) a[0].append(1); }", Code::InvalidArrayMutation);
		}

		TEST (SemanticFlow, RevalidatesIndexedReceiversAcrossCallsAndResizes) {
			const std::string s_cell   = "typedef<struct> Cell { pub int[]? rows; }\n";
			const std::string s_shared = s_cell + "typedef<class> Box(pub def<Cell[]> cells) {}\nfn f(Box a, Box b) { if (a.cells[0].rows != null) { ";
			const std::string s_read   = "; a.cells[0].rows.append(1); } }";
			EXPECT_NO_THROW(checkSource(s_shared + "b.cells.reserve(8)" + s_read));
			expectError(s_shared + "b.cells.clear()" + s_read, Code::NullablePayloadAccess);
			const std::string s_deferred = s_cell + "fn f(Cell[] a, Cell replacement, usize i) { int change = { ";
			const std::string s_argument = " = replacement; return 1; }; if (a[0].rows != null) a[0].rows.append(change); }";
			EXPECT_NO_THROW(checkSource(s_deferred + "a[1]" + s_argument));
			expectError(s_deferred + "a[i]" + s_argument, Code::NullablePayloadAccess);
			const std::string s_getter = s_cell + "typedef<class> Bag { pub operator [](usize index) -> Cell = { null }; }\n";
			expectError(s_getter + "fn f(Bag bag) { if (bag[0].rows != null) bag[0].rows.append(1); }", Code::NullablePayloadAccess);
			const std::string s_struct = s_cell + R"(fn ping() {}
typedef<struct> Bag { pub Cell[] cells;
    mt run() { if (cells[0].rows != null) { ping(); cells[0].rows.append(1); } }
})";
			EXPECT_NO_THROW(checkSource(s_struct));
			expectError(s_struct + "\ntypedef<class> Box {}", Code::NullablePayloadAccess);
		}

		TEST (SemanticFlow, NarrowsTheCheckedArraySlotUntilItsStorageCanChange) {
			const std::string start = "const usize SLOT = 1; fn<int> f(int?[] a, usize i) { if (null == a[SLOT]) return 0; ";
			const std::string read  = " return a[2 - 1] + 1; }";
			for (const char *write :
			     { "a[0] = null;", "a[SLOT - 1] = null;", "a[usize::min] = null;", "a.reserve(8);", "while (i > 0) { a[SLOT - 1] = null; i--; }" })
				EXPECT_NO_THROW(checkSource(start + write + read)) << write;
			for (const char *write : { "a[1] = null;", "a[SLOT] = null;", "a[i] = null;", "a = [null, null];", "a.clear();", "a.insert(0, null);",
			                           "a.removeAt(0);", "if (i == 0) a[1] = null;" })
				expectError(start + write + read, Code::NullablePayloadAccess);
			expectError("fn<int> f(int?[] a) { if (a[1] != null) return a[0] + 1; return 0; }", Code::NullablePayloadAccess);
			expectError("fn<int> f(int?[] a, usize i) { if (a[i] != null) return a[i] + 1; return 0; }", Code::NullablePayloadAccess);
			expectError("fn<int> f(int?[] a) { usize i = { a[0] = null; return 0; }; if (a[i::min] != null) return a[0] + 1; return 0; }",
			            Code::NullablePayloadAccess);
			expectError("typedef<class> Box(pub def<int?[]> a); fn<int> f(Box x, Box y) { if (x.a[1] == null) return 0; y.a[1] = null; return x.a[1] + 1; }",
			            Code::NullablePayloadAccess);
			expectError("typedef<class> Bag { pub operator [](usize i) -> int? = null; } fn<int> f(Bag b) { if (b[1] != null) return b[1] + 1; return 0; }",
			            Code::NullablePayloadAccess);
			expectError("fn f(int[]?[] a) { usize capacity = { a[1] = null; return 8; }; if (a[1] != null) a[1].reserve(capacity); }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticFlow, KeepsChecksForArraySlotsBeforeAShift) {
			const std::string start = "const usize SLOT = 1; fn<int> f(int?[] a, usize i) { if (a[SLOT] == null) return 0; ";
			const std::string read  = " return a[1] + 1; }";
			for (const char *write :
			     { "a.append(null);", "a.insert(2, null);", "a.removeAt(SLOT + 1);", "while (i > 0) { a.append(null); a.removeAt(2); i--; }",
			       "int change = { a.insert(2, null); return 0; }; int n = change;" })
				EXPECT_NO_THROW(checkSource(start + write + read)) << write;
			for (const char *write :
			     { "a.insert(SLOT, null);", "a.removeAt(1);", "a.insert(i, null);", "a.removeAt(i);", "while (i > 0) { a.removeAt(0); i--; }",
			       "a.append(if (true) { a[1] = null; 0; } else 1);", "int change = { a.insert(1, null); return 0; }; int n = change;" })
				expectError(start + write + read, Code::NullablePayloadAccess);
			expectError("typedef<class> Box(pub def<int?[]> a); fn<int> f(Box x, Box y) { if (x.a[1] == null) return 0; y.a.removeAt(0); return x.a[1] + 1; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticFlow, RequiresPresentStorageWhileSelectingAnIndexedWrite) {
			for (const char *type : { "int[]?", "int[1]?" }) {
				const std::string start = "fn f(" + std::string(type) + " a) { int clear = { a = null; return 0; }; if (a != null) ";
				for (const char *write : { "a[clear] = 2;", "a[clear] += 2;", "a[clear]++;" }) expectError(start + write + " }", Code::NullablePayloadAccess);
				EXPECT_NO_THROW(checkSource(start + "{ int n = a[clear]; } }"));
			}
			expectError("fn f(int[][]? a) { int i = { a = null; return 0; }; if (a != null) a[i][0] = 1; }", Code::NullablePayloadAccess);
			expectError("fn f(int[][]? a) { if (a != null) a[if (true) { a = null; 0; } else 0][if (true) { a = [[1]]; 0; } else 0]++; }",
			            Code::NullablePayloadAccess);
			expectError("fn f(int[]?[] a) { int i = { a[0] = null; return 0; }; if (a[0] != null) a[0][i]++; }", Code::NullablePayloadAccess);
			expectError("typedef<struct> S { pub int n; } fn f(S[1]? a) { int i = { a = null; return 0; }; if (a != null) a[i].n++; }",
			            Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource("fn f(int[]?[] a) { int i = { a[1] = null; return 0; }; if (a[0] != null) a[0][i]++; }"));
			EXPECT_NO_THROW(checkSource("fn f(int[] a, int[]? b) { int i = { b = null; return 0; }; if (b != null) a[b[i]]++; }"));
			EXPECT_NO_THROW(checkSource("typedef<class> Box(pub def<int[]> a); fn f(Box? b) { int i = { b = null; return 0; }; if (b != null) b.a[i]++; }"));
			EXPECT_NO_THROW(checkSource("fn f(int[]? a) { if (a != null) a[0] += (if (true) { a = [1]; 2; } else 0); }"));
		}

		TEST (SemanticFlow, CarriesPresenceThroughGuardsAndExitingFallbacks) {
			const std::string s_reader = "typedef<class> Reader (pub def<int> n) { pub mt<int> take(int x) = x; }\n";
			EXPECT_NO_THROW(checkSource(s_reader + "fn<int?> f(Reader? r) = r?.take(r.n);"));
			expectError(s_reader + "fn<int> f(Reader? r) { int? n = r?.take(r.n); return r.n; }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource("fn<int> f(int? v) { def n = v ?: if (true) { return 0; } else { 1; }; return v; }"));
			expectError("fn<int> f(int? v) { def n = v ?: 0; return v; }", Code::ReturnType);
		}

		TEST (SemanticFlow, InfersBindingsOnlyWhenTheirTypesHaveKnownNullability) {
			expectError("fn f(int? item) { def copy = item; }", Code::ExplicitNullableType);
			expectError("fn f(int? item) { def first, second = item; }", Code::ExplicitNullableType);
			expectError("fn f(int?[] items) { for (def item <- items) {} }", Code::ExplicitNullableType);
			expectError("fn<T[]> f<T>(T[] items) { def copy = items; return copy; }", Code::ExplicitNullableType);
			EXPECT_NO_THROW(checkSource("fn<int> f(int? item) { if (item == null) return 0; def copy = item; return copy; }"));
			EXPECT_NO_THROW(checkSource("typedef<class> Base {}\nfn<T> f<T:Base>(T source) { def copy = source; return copy; }"));
		}

		TEST (SemanticFlow, ResolvesStateDispatchAfterItsOperandsAndDefaults) {
			for (const char *s_body : { "if (p is Stopped) return p::run(); return 0;", "if (!(p is Stopped)) return 0; def alias = p; return alias::run(1);",
			                            "if (flag) { p -> Stopped; } else { p -> Stopped; } return p::run(1);",
			                            "if (p is Stopped) return p::run(if (flag) { p = other; 1; } else { 2; }); return 0;",
			                            "while (p is Stopped) { return p::run(); } return 0;" }) {
				// Knowing Stopped is active leaves open the possibility that Ready is active too.
				EXPECT_NO_THROW(checkSource(S_PLAYER + "fn<int> test(Player p, Player other, bool flag) { " + s_body + " }"));
			}
			const CheckedProgram cp_program = checkSource(S_PLAYER + R"(fn<int> exact() {
    def p = Player::new();
    p -> Ready;
    return p::run();
}
fn<int> changed() {
    def p = Player::new();
    p <- Ready;
    p -> Stopped;
    return p::run(if (true) { p -> Ready; 1; } else { 2; });
}
fn<int> unknown(Player p) {
    p -> Stopped;
    return p::run(restore(p));
}
)");
			const Symbol        *sym_ready  = &cp_program.units.front()->getGlobals().at("Player").front().members.at("Ready").front();
			for (const char *s_name : { "exact", "changed" }) {
				const ExpressionInfo &ei = cp_program.expressions.at(&returned(body(cp_program, s_name).statements.back()));
				EXPECT_EQ(ei.receiverChecks.knownState, sym_ready);
				EXPECT_FALSE(ei.receiverChecks.activeState);
			}
			const ExpressionInfo &ei_unknown = cp_program.expressions.at(&returned(body(cp_program, "unknown").statements.back()));
			EXPECT_TRUE(ei_unknown.receiverChecks.activeState);
			EXPECT_TRUE(ei_unknown.receiverChecks.atAccess);
			EXPECT_NO_THROW(checkSource(R"(typedef<class> C {
    pub state<int> ::run(C item, int n ?: restore(item));
    pub default state<void> Ready { mt<int> run(C item, int n) = n; }
    pub state<void> Other {}
}
fn<int> restore(C c) { c -> Ready; return 1; }
fn<int> test(C c) { c -> Other; return c::run(c); }
)"));
		}

		TEST (SemanticFlow, TracksStateMembershipIndependentlyThroughAliasesAndBranches) {
			const std::string player = R"(typedef<class> Player(int id) {
    pub Player() : (0) {}
    pub state<int> ::score();
    pub state<void> Ready { mt<int> score() = 1; }
    pub state<void> Playing { mt<int> score() = 2; }
    pub state<void> Silent;
}
)";
			for (const char *body :
			     { "p -> Playing; def alias = p; alias -> Ready; return p::score();",
			       "p -> Ready; if (flag) p -> Playing; else p -> Playing; return p::score();", "p -> Playing; p <- Ready; return p::Ready::score();",
			       "if (!(p is Ready)) return p::Ready::score(); return 0;", "return p::Silent::score();",
			       "def a = Player::new(); a -> Ready; a -> Playing; def b = Player::new(); b <- Ready; return a::score();" }) {
				SCOPED_TRACE(body);
				expectError(player + "fn<int> f(Player p, bool flag) { " + body + " }", Code::InvalidStateDispatch);
			}
			for (const char *body :
			     { "p -> Playing; p -> Ready; return p::Playing::score();", "def alias = p; p -> Playing; p -> Ready; alias <- Ready; return p::score();",
			       "p -> Ready; if (flag) p -> Playing; return p::score();", "p -> Ready; while (flag) { p -> Playing; } return p::Ready::score();",
			       "if (p is Ready && p is Playing) return p::Playing::score(); return 0;" }) {
				SCOPED_TRACE(body);
				EXPECT_NO_THROW(checkSource(player + "fn<int> f(Player p, bool flag) { " + body + " }"));
			}
		}

		TEST (SemanticFlow, RejectsStateCallsOnProvenEmptyReceivers) {
			for (const char *s_body :
			     { "return Player::new()::read();", "def p = Player::new(); def alias = p; return alias::read();",
			       "def p = if (flag) { Player::new(); } else { Player::new(); }; return p::read();",
			       "def p = Player::new(); while (flag) { p = Player::new(); } return p::read();",
			       "Player? p = Player::new(); if (p != null) return p::read(); return 0;", "def p = Player::new(); return p::withDefault(p, 1);",
			       "def p = Player::new(); if (p is Playing) p -> Playing(null); return p::read();" }) {
				expectError(S_EMPTY_PLAYER + "fn<int> test(bool flag) { " + s_body + " }", Code::InvalidStateDispatch);
			}
			expectError("typedef<class> Device(int id) { pub Device() : (1) {} pub state<int> ::read(); }\n"
			            "fn<int> test() = Device::new()::read();",
			            Code::InvalidStateDispatch);
			expectError(S_EMPTY_PLAYER + "fn<int> test(Player? p) = p::read();", Code::NullablePayloadAccess);
			expectError(S_EMPTY_PLAYER + "fn<int> test() { def p = Player::new(); p::delete; return p::read(); }", Code::DeletedClassAccess);
		}

		TEST (SemanticFlow, TracksEmptyReceiversThroughTransitionsAndPossibleEffects) {
			const CheckedProgram cp_program  = checkSource(S_EMPTY_PLAYER + R"(typedef<class> Child(int id) : Player(true) {
    pub Child() : (0) {}
}
fn<int> alias() {
    def p = Player::new();
    def controls = p;
    controls -> Playing(null);
    return p::read();
}
fn<int> argument() {
    def p = Player::new();
    def controls = p;
    return p::read(if (true) { controls -> Playing(null); 1; } else { 2; });
}
fn<int> mixed(bool flag) {
    def p = Player::new();
    if (flag) p -> Playing(null);
    return p::read();
}
fn<int> loop(bool flag) {
    def p = Player::new();
    while (flag) { p -> Playing(null); }
    return p::read();
}
fn<int> helper() {
    def p = Player::new();
    start(p);
    return p::read();
}
fn<int> secondary() { return Player::new(true)::read(); }
fn<int> inherited() { return Child::new()::read(); }
fn<int> baseView(Player p) { return p::read(); }
fn<int> omitted() { def p = Player::new(); return p::withDefault(p); }
fn<int> hook() { def p = Player::new(); p -> Starting; return p::read(); }
fn<int> unreachable() {
    def p = Player::new();
    if (p is Paused) return p::read();
    return 0;
}
)");
			const Symbol        *sym_playing = &cp_program.units.front()->getGlobals().at("Player").front().members.at("Playing").front();
			for (const char *s_name : { "alias", "argument" }) {
				SCOPED_TRACE(s_name);
				const ReceiverChecks &checks = cp_program.expressions.at(&returned(body(cp_program, s_name).statements.back())).receiverChecks;
				EXPECT_EQ(checks.knownState, sym_playing);
				EXPECT_FALSE(checks.activeState);
			}
			for (const char *s_name : { "mixed", "loop", "helper", "secondary", "inherited", "baseView", "omitted", "hook" }) {
				SCOPED_TRACE(s_name);
				const ReceiverChecks &checks = cp_program.expressions.at(&returned(body(cp_program, s_name).statements.back())).receiverChecks;
				EXPECT_EQ(checks.knownState, nullptr);
				EXPECT_TRUE(checks.activeState);
			}
		}

		TEST (SemanticFlow, CapturesReceiversAndRestrictsDestructorPrivileges) {
			const std::string s_class = "typedef<class> C (pub def<int> n) { pub C() : (1) {}\n pub mt<int> read(int x) = x; }\n";
			expectError(s_class + "fn<int> f(C c) = c.read(if (true) { c::delete; 1; } else { 2; });", Code::DeletedClassAccess);
			expectError(s_class + "fn f(C c) { c.n = if (true) { c::delete; 1; } else { 2; }; }", Code::DeletedClassAccess);
			const CheckedProgram cp_program =
			    checkSource(s_class + "fn<int> destroy(C c) { c::delete; return 1; }\nfn<int> f() { def c = C::new(); return c.read(destroy(c)); }");
			const ReceiverChecks &checks = cp_program.expressions.at(&returned(body(cp_program, "f").statements.back())).receiverChecks;
			EXPECT_FALSE(checks.beforeArguments);
			EXPECT_TRUE(checks.atAccess);
			EXPECT_NO_THROW(checkSource("typedef<class> C (pub def<int> n) { ~C { def copy = self.n; } }"));
			expectError("typedef<class> C { ~C { self::delete; } }", Code::DeletedClassAccess);
			expectError("typedef<class> C (pub def<int> n) { ~C { def alias = self; def copy = alias.n; } }", Code::DeletedClassAccess);
			EXPECT_NO_THROW(checkSource("fn f() { C? empty = null; empty::delete; empty::delete; }\ntypedef<class> C {}"));
		}

		TEST (SemanticFlow, KeepsDestructorReceiverAccessThroughImmediateInterfaceCasts) {
			const std::string           s_views    = R"(typedef<interface> Read {
    pub mt<int> read();
    pub mt<int> report() = default (self.read());
}
typedef<interface> More : Read {}
fn<int> throughAlias(Read view) = view.report();
typedef<class> Item : More {
    pub override mt<int> read() = 7;
    ~Item { )";
			const CheckedProgram        cp_program = checkSource(s_views + "((self -> More) -> Read).report(); throughAlias(self); } }");
			const SymbolScope          &ss_globals = cp_program.units.front()->getGlobals();
			const Symbol               &sym_report = ss_globals.at("Read").front().members.at("report").front();
			const MemberCallExpression &mc_call    = firstDestructorCall(ss_globals.at("Item").front());
			const ExpressionInfo       &ei_call    = cp_program.expressions.at(&mc_call);
			ASSERT_TRUE(ei_call.dispatch);
			EXPECT_EQ(ei_call.dispatch->kind, DispatchKind::Interface);
			EXPECT_EQ(ei_call.dispatch->contract.symbol, &sym_report);
			EXPECT_TRUE(cp_program.isDirectReceiver(*mc_call.receiver));
			EXPECT_FALSE(ei_call.receiverChecks.beforeArguments);
			EXPECT_FALSE(ei_call.receiverChecks.atAccess);

			const auto &mc_default = dynamic_cast<const MemberCallExpression &>(bodyExpression(sym_report));
			EXPECT_TRUE(cp_program.isDirectReceiver(*mc_default.receiver));
			const MemberCallExpression &mc_alias = dynamic_cast<const MemberCallExpression &>(bodyExpression(ss_globals.at("throughAlias").front()));
			EXPECT_FALSE(cp_program.isDirectReceiver(*mc_alias.receiver));
			EXPECT_TRUE(cp_program.expressions.at(&mc_alias).receiverChecks.beforeArguments);
			EXPECT_TRUE(cp_program.expressions.at(&mc_alias).receiverChecks.atAccess);

			for (const char *s_use :
			     { "def alias = self -> More; (alias -> Read).report();", "(self -> Read)::delete;", "def alias = self -> Read; alias::str;" })
				expectError(s_views + s_use + " } }", Code::DeletedClassAccess);
			EXPECT_NO_THROW(checkSource(s_views + "(self -> Read)::str; } }"));
		}

		TEST (SemanticFlow, ChecksTheObjectReturnedByACastOperatorDuringDestruction) {
			const CheckedProgram        cp_program = checkSource(R"(typedef<interface> Read { pub mt<int> read(); }
typedef<class> Proxy(pub def<Read> target) {
    pub operator<Read> ->() = target;
    ~Proxy { (self -> Read).read(); }
})");
			const MemberCallExpression &mc_call    = firstDestructorCall(cp_program.units.front()->getGlobals().at("Proxy").front());
			ASSERT_NE(cp_program.expressions.at(mc_call.receiver.get()).argumentContract, nullptr);
			EXPECT_FALSE(cp_program.isDirectReceiver(*mc_call.receiver));
			const ReceiverChecks &rc_result = cp_program.expressions.at(&mc_call).receiverChecks;
			EXPECT_TRUE(rc_result.beforeArguments);
			EXPECT_TRUE(rc_result.atAccess);
		}

		TEST (SemanticFlow, WritesProvePresenceOnlyAtStableLocations) {
			EXPECT_NO_THROW(checkSource("fn<int> f(int?[] a) { a[0] = 41; a[0] += 1; return a[0]; }"));
			expectError("fn<int> f(int?[] a, usize i) { a[i] = 42; return a[i]; }", Code::ReturnType);
			expectError("fn<int> f(int?[] a) { a[0] = 42; a[0] = null; return a[0]; }", Code::ReturnType);
			expectError("fn<int> f(int?[] a) { a[0] = 42; a.insert(0, null); return a[0]; }", Code::ReturnType);
			expectError("fn<int> f(int?[] a) { int?& r = a[0]; a[0] = 42; r = null; return a[0]; }", Code::ReturnType);
			const std::string box = "typedef<class> Cell(pub def<int?> n); typedef<class> Box(pub def<Cell> cell); ";
			EXPECT_NO_THROW(checkSource(box + "fn<int> answer() = 42; fn<int> f(Cell c) { c.n = answer(); return c.n; }"));
			EXPECT_NO_THROW(checkSource(box + "fn<int> f(Box a) { a.cell.n = 42; return a.cell.n; }"));
			expectError(box + "fn<int> f(Box a, Box b, Cell c) { a.cell.n = if (true) { b.cell = c; 42; } else 0; return a.cell.n; }", Code::ReturnType);
		}

		TEST (SemanticFlow, PreservesIndependentStorageAndChecksTheCapturedOwner) {
			const std::string s_struct = R"(typedef<struct> Cell {
    pub int? value;
    pub mt clear() { value = null; }
}
typedef<class> Box (pub def<Cell> cell);
)";
			EXPECT_NO_THROW(checkSource(s_struct + "fn<int> f(Cell a, Cell b) { if (a.value == null) return 0; b.value = null; return a.value; }"));
			expectError(s_struct + "fn<int> f(Cell a) { if (a.value == null) return 0; a.clear(); return a.value; }", Code::ReturnType);
			expectError(s_struct + "fn f(Box a) { a.cell.value = if (true) { a::delete; 1; } else { 2; }; }", Code::DeletedClassAccess);
			expectError(s_struct + "fn<int> f(Box a, Box b) { a.cell.value = if (true) { a = b; 1; } else { 2; }; return a.cell.value; }", Code::ReturnType);
			const std::string s_counter = "typedef<class> Counter { pub operator +=(int n) {} }\n";
			expectError(s_counter + "fn f(Counter a) { a += if (true) { a::delete; 1; } else { 2; }; }", Code::DeletedClassAccess);
			expectError(s_counter + "fn f(Counter a) { a::delete; a += 1; }", Code::DeletedClassAccess);
		}

		TEST (SemanticFlow, RequiresStoredArraysToStayPresentThroughMutationArguments) {
			const std::string s_setup = "fn f() { int[]? items = [1]; int clear = { items = null; return 0; }; if (items != null) ";
			for (const char *s_call : { "items.append(clear)", "items.insert(0, clear)", "items.removeAt(clear -> usize)", "items.reserve(clear -> usize)" })
				expectError(s_setup + s_call + "; }", Code::NullablePayloadAccess);
			expectError("typedef<class> Box { pub def<int[]?> items = [1]; }\nfn f(Box box, Box alias) { int arg = { alias.items = null; return 1; }; "
			            "if (box.items != null) box.items.append(arg); }",
			            Code::NullablePayloadAccess);
			expectError("typedef<struct> Row { pub int[] items; }\nfn f(Row? row) { int arg = { row = null; return 1; }; "
			            "if (row != null) row.items.append(arg); }",
			            Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(s_setup + "items.append(2); }"));
			EXPECT_NO_THROW(checkSource("fn f() { int[]? a = [1]; int[]? b = [2]; int arg = { b = null; return 1; }; "
			                            "if (a != null) a.append(arg); }"));
			EXPECT_NO_THROW(checkSource("fn f(int[]? a) { if (a != null) a.append(if (true) { return; } else { 1; }); }"));
			expectError("typedef<struct> Cell { pub mt set(int n) {} }\nfn f(Cell? cell) { int arg = { cell = null; return 1; }; "
			            "if (cell != null) cell.set(arg); }",
			            Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource("typedef<class> Cell { pub mt set(int n) {} }\nfn f(Cell? cell) { int arg = { cell = null; return 1; }; "
			                            "if (cell != null) cell.set(arg); }"));
		}

		TEST (SemanticFlow, ChecksTheOriginalStorageOfGuardedArrayMutations) {
			expectError("fn f(final int[]? a) { a?.append(1); }", Code::ImmutableBinding);
			expectError("fn f() { int[]? a := []; a?.reserve(8); }", Code::ImmutableBinding);
			expectError("typedef<class> Box(pub final int[]? a);\nfn f(Box b) { b.a?.clear(); }", Code::ImmutableBinding);
			expectError("typedef<struct> Bag { pub int[]? a; }\nfn f(final Bag? b) { b?.a?.clear(); }", Code::ImmutableBinding);
			expectError("fn f(int[]?[] rows) { rows[0]?.clear(); }", Code::InvalidArrayMutation);
			expectError("fn f(int[]? a) { int n = { a = null; return 1; }; a?.append(n); }", Code::NullablePayloadAccess);
			expectError("typedef<struct> Bag { pub int[]? a; }\nfn f(Bag? b) { int n = { b = null; return 1; }; b?.a?.append(n); }",
			            Code::NullablePayloadAccess);
			const std::string rows = "fn f(int[]?[] a, usize i) { usize n = { a[0] = null; return 8; }; ";
			expectError(rows + "a[i]?.reserve(n); }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(rows + "a[1]?.reserve(n); }"));
			const std::string box = "typedef<class> Box(pub def<int[]?> a);\nfn<Box> get(Box b) = b;\n";
			expectError(box + "fn f(Box b) { int n = { b.a = null; return 1; }; get(b).a?.append(n); }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(box + "fn<Box?> find(Box? b) = b; fn<int> pick<T>(T x) = 42; fn f(Box? b) { pick(find(b)?.a?.removeAt(0)); }"));
		}

		TEST (SemanticFlow, InvalidatesSharedPresenceWhenValueEqualityCanCallUserCode) {
			const std::string s_box = R"(typedef<class> Box { pub def<string?> name = "live"; }
typedef<struct> Probe { Box box; pub operator ==(Probe other) { self.box.name = null; return true; } }
typedef<struct> Wrapped { Probe?[] probes; }
typedef<class> Base(int seed) { pub Base() : (0) {} }
typedef<class> Child : Base { pub operator ==(Object other) = true; }
typedef<interface> View {}
typedef<class> Viewed : View { pub operator ==(Object other) = true; }
typedef<class> Plain {}
)";
			for (const char *s_array : { "Probe[]", "Probe?[][]", "Base[]", "View[]", "Wrapped", "Wrapped?[]" }) {
				for (const char *s_op : { " == ", " != " })
					expectError(s_box + "fn<usize> f(Box box, " + s_array + " a) { if (box.name != null && a" + s_op + "a) return box.name::size; return 0; }",
					            Code::NullablePayloadAccess);
			}
			expectError(s_box + "fn f(Wrapped a, Wrapped b, bool value ?: a == b) {}", Code::InvalidParameterDefault);
			const CheckedProgram cp_program = checkSource(s_box + R"(fn<bool> compared(Probe[] values) = values == values;
fn<bool> primitive(int[][] values) = values != values;
fn<usize> use(Box box, int[][] values) { if (box.name != null && values == values) return box.name::size; return 0; }
fn<usize> local(string? name, Probe[] values) { if (name != null && values == values) return name::size; return 0; }
fn<usize> bounded<T: Plain>(Box box, T[] values) { if (box.name != null && values == values) return box.name::size; return 0; }
)");
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			EXPECT_TRUE(cp_program.expressions.at(&bodyExpression(ss_globals.at("compared").front())).nestedEqualityMayCall);
			EXPECT_FALSE(cp_program.expressions.at(&bodyExpression(ss_globals.at("primitive").front())).nestedEqualityMayCall);
		}

		TEST (SemanticFlow, NumberEqualityAccountsForClassOperators) {
			const std::string source = R"(typedef<class> Box { pub def<string?> name = "live"; }
typedef<class> Amount(pub Box box) : Number {
    pub operator ==(Amount other) { box.name = null; return true; }
}
typedef<struct> Reading { pub Number value; }
)";
			for (const char *type : { "Number", "Number?", "Number[]", "Number?[][]", "Reading", "Reading[]" }) {
				expectError(source + "fn<usize> f(Box box, " + type + " a) { if (box.name != null && a == a) return box.name::size; return 0; }",
				            Code::NullablePayloadAccess, STANDARD_LIBRARY);
			}
			expectError(source + "fn f(Number a, Number b, bool value ?: a != b) {}", Code::InvalidParameterDefault, STANDARD_LIBRARY);
			EXPECT_NO_THROW(checkSource(source + "fn<usize> f(Box box, Number a) { if (box.name != null && a == 1) return box.name::size; return 0; }", {},
			                            STANDARD_LIBRARY));
		}

		TEST (SemanticFlow, CarriesFactsIntoSpecializationsAndSkipsExitedOperands) {
			const std::string s_interface = R"(typedef<interface> Reader { pub mt<int> read(); }
typedef<class> Box : Reader { pub mt<int> read() = 1; }
)";
			expectError(s_interface + "fn<int> f(Box b) { Reader alias = b; b::delete; return alias.read(); }", Code::DeletedClassAccess);
			const CheckedProgram cp_program  = checkSource(s_interface + R"(fn<int> maybe<T:Reader>(T value, bool drop) {
    if (drop) value::delete;
    return value.read();
}
fn<int> closed(Box box) = maybe<Box>(box, false);
)");
			const Symbol        &sym_generic = cp_program.units.front()->getGlobals().at("maybe").front();
			const ResolvedType   rt_box      = cp_program.declarations.at(&cp_program.units.front()->getGlobals().at("closed").front()).parameters.front();
			const BodyFacts     &bf_closed   = cp_program.instances.at({ .declaration = &sym_generic, .receiver = std::nullopt, .arguments = { rt_box } }).body;
			const StatementPtr  &sp_branch   = body(cp_program, "maybe").statements.front();
			EXPECT_TRUE(bf_closed.controlFlow.at(sp_branch.get()).fallsThrough);
			const Expression &e_call = returned(body(cp_program, "maybe").statements.back());
			EXPECT_TRUE(bf_closed.expressions.at(&e_call).receiverChecks.atAccess);
			EXPECT_NO_THROW(checkSource(S_ITEM + "fn<bool> f(Item a) { a::delete; return a === a; }"));
			expectError(S_ITEM + "fn<bool> f(Item a) { a::delete; return a == a; }", Code::DeletedClassAccess);
			EXPECT_NO_THROW(checkSource(S_ITEM + "fn<int> f(Item a) { a::delete; int? n = 1; return n ?: a.value; }"));
			EXPECT_NO_THROW(checkSource(S_ITEM + "fn<int> f(Item? a) { if (a == null) { a::delete; return 0; } return a.value; }"));
			EXPECT_NO_THROW(
			    checkSource("fn<int> f() { while (true) { def x = (if (true) { return 1; } else { 0; }) + (if (true) { break; } else { 0; }); } }"));
			const CheckedProgram cp_guarded =
			    checkSource("typedef<class> C(int n) { pub C() : (0) { self::delete; }\n pub mt<int> n() = 1; }\nfn<int> f() = C::new().n();");
			const Symbol &sym_f = cp_guarded.units.front()->getGlobals().at("f").front();
			EXPECT_TRUE(cp_guarded.expressions.at(&bodyExpression(sym_f)).receiverChecks.atAccess);
		}

	}
}
