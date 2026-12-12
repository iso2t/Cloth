// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "checked_program_test.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/stmt/statements.hpp>

#include "ast/decl/declarations.hpp"
#include "ast/expr/expression.hpp"
#include "ast/expr/expressions.hpp"
#include "cde/cloth_diagnostic.hpp"
#include "cde/diagnostic_code.hpp"
#include "gtest/gtest.h"
#include "semantic/checked_program.hpp"
#include "semantic/resolved_type.hpp"
#include "semantic/symbol_table.hpp"
#include "token/token.hpp"

namespace cloth::test {
	namespace {

		void expectDiagnosticLabels (const std::string &source, cde::DiagnosticCode code, const std::string &message,
		                             const std::vector<std::pair<std::string, std::string>> &labels, const std::filesystem::path &library = {}) {
			SCOPED_TRACE(source);
			try {
				checkSource(source, {}, library);
				FAIL() << "Expected a semantic diagnostic";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), code);
				EXPECT_EQ(error.getMessage(), message);
				ASSERT_EQ(error.getSourceLabels().size(), labels.size());
				for (std::size_t st_index = 0; st_index < labels.size(); ++st_index) {
					const cde::SourceLabel &sl_label = error.getSourceLabels()[st_index];
					EXPECT_EQ(sl_label.span.toString(), labels[st_index].first);
					EXPECT_EQ(sl_label.text, labels[st_index].second);
				}
			}
		}

		TEST (SemanticChecking, RejectsInvalidConstantInitializersEvenWhenUnused) {
			using Code = cde::DiagnosticCode;
			expectError("fn<int> read() = 1; const int A = read();", Code::InvalidConstant);
			expectError("fn<int> read() = 1; const int A = read()::max;", Code::InvalidConstant);
			expectError("const int A = B; const int B = Box.C; typedef<struct> Box { pub const int C = A; }", Code::ConstantCycle);
			expectError("const int N = N;", Code::ConstantCycle);
			expectError("const int Z = 0; const int N = 1 / Z;", Code::IntegerZeroDivisor);
			expectError("const bool A = true && (1 / (2 - 2) == 0);", Code::IntegerZeroDivisor);
			expectError("const bool A = false || (1 / (2 - 2) == 0);", Code::IntegerZeroDivisor);
			expectError("const bool A = false && missing;", Code::UnknownName);
			expectError("const bool A = true || \"wrong\";", Code::BinaryOperands);
			expectError("const int N = 2 ** (1 - 2);", Code::NegativeExponent);
			expectError("const int<8> N = 128;", Code::IntegerRange);
			expectError("const int[] N = [1, 2];", Code::InvalidConstant);
			expectError("typedef<class> Box(int value) { const int BAD = value; }", Code::UnknownName);
		}

		TEST (SemanticChecking, EnforcesConstantScopeAndImmutability) {
			using Code = cde::DiagnosticCode;
			expectError("const int N = 1; fn update() { N = 2; }", Code::ImmutableBinding);
			expectError("typedef<struct> Box { pub const int N = 1; } fn update() { Box.N++; }", Code::ImmutableBinding);
			expectError("typedef<class> Box { const int N = 1; } fn<int> read() = Box.N;", Code::PrivateClassMember);
			expectError("const int N = 1; fn use() { def p = &N; }", Code::InvalidStorageReference);
			expectError("const int N = 1; fn<int> N() = 2;", Code::DuplicateDeclaration);
			expectError("typedef<struct> Box { int N; const int N = 1; }", Code::DuplicateDeclaration);
		}

		TEST (SemanticChecking, FindsTheNearestTypeOrConstantInLexicalScope) {
			const auto  program = checkSource("const int Box = 1; typedef<class> Outer {"
			                                  "  typedef<struct> Box { pub const int N = 42; }"
			                                  "  pub const int RESULT = Box.N; }");
			const auto &outer   = program.units.front()->getGlobals().at("Outer").front();
			const auto &value   = program.constants.at(&outer.members.at("RESULT").front());
			EXPECT_EQ(std::get<IntegerConstant>(std::get<NumericConstant>(value)).magnitude, IntegerValue{ 42 });
		}

		TEST (SemanticChecking, DistinguishesMissingElseFromAnEmptyElseBlock) {
			using Code                     = cde::DiagnosticCode;
			const std::string missingElse  = "A conditional value requires else";
			const std::string missingValue = "Conditional branch needs a value";
			expectDiagnosticLabels("fn<int> choose(bool flag) {\n    return if (flag) { 1; };\n}", Code::MissingElse, missingElse,
			                       { { "2:12-2:28", missingElse } });
			expectDiagnosticLabels("fn<int> choose(bool flag) {\n    return if (flag) { 1; } else {};\n}", Code::MissingBranchValue, missingValue,
			                       { { "2:34-2:36", missingValue } });
			EXPECT_NO_THROW(checkSource("fn choose(bool flag) { if (flag) {} else {} }"));
		}

		TEST (SemanticChecking, JoinsRepresentedTypesPerResultAcrossContinuingArms) {
			const CheckedProgram  program = checkSource(R"(fn<typeinfo, typeinfo> choose(bool stop, bool left) =
    if (false) { bool::type, bool::type; }
    else if (stop) { return string::type, string::type; }
    else if (left) { int::type, bool::type; }
    else { int::type, float::type; };)");
			const Symbol         &choose  = program.units.front()->getGlobals().at("choose").front();
			const ExpressionInfo &result  = program.expressions.at(&bodyExpression(choose));
			ASSERT_EQ(result.types.size(), 2u);
			EXPECT_EQ(result.representedAt(0), ResolvedType(KInteger));
			EXPECT_FALSE(result.representedAt(1));
		}

		TEST (SemanticChecking, DistinguishesVoidStatePayloadFromMissingDeclarationValueType) {
			const CheckedProgram program  = checkSource("typedef<class> Host { state<void> Ready {} }\nfn run() {}");
			const auto          &globals  = program.units.front()->getGlobals();
			const Symbol        &state    = globals.at("Host").front().members.at("Ready").front();
			const auto          &function = program.declarations.at(&globals.at("run").front());
			EXPECT_EQ(program.declarations.at(&state).requireValueType(), ResolvedType(KVoid));
			EXPECT_THROW(static_cast<void>(function.requireValueType()), std::logic_error);
		}

		TEST (SemanticChecking, ResolvesCanonicalNamesInOverloadsTypesAndBindings) {
			const CheckedProgram       cp_program  = checkSource("typedef<struct> Bo\u00eete<\u00c9> { pub E\u0301 co\u00fbt; }\n"
			                                                     "fn<int> caf\u00e9(Boi\u0302te<int> b) = b.cou\u0302t;\n"
			                                                     "fn<bool> cafe\u0301(bool pr\u00eat) = pre\u0302t;\n"
			                                                     "fn<bool> use() = caf\u00e9(pre\u0302t = true);\n"
			                                                     "fn<int> distinct(int A, int \uff21, int a) = A + \uff21 + a;\n");
			const SymbolScope         &ss_globals  = cp_program.units.front()->getGlobals();
			const std::vector<Symbol> &v_overloads = ss_globals.at("caf\u00e9");
			ASSERT_EQ(v_overloads.size(), 2u);
			EXPECT_EQ(v_overloads[1].name.getLexeme(), "cafe\u0301");
			EXPECT_EQ(cp_program.expressions.at(&bodyExpression(ss_globals.at("use").front())).symbol, &v_overloads[1]);
		}

		TEST (SemanticChecking, UnicodeDiagnosticsPreserveWrittenNamesAndByteSpans) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels("typedef<struct> Caf\u00e9 {}\ntypedef<struct> Cafe\u0301 {}", Code::DuplicateDeclaration,
			                       "'Cafe\u0301' is declared more than once in this scope",
			                       { { "2:17-2:23", "redeclared here" }, { "1:17-1:22", "first declared here" } });
			expectDiagnosticLabels("fn<int> read() = cafe\u0301;", Code::UnknownName, "Unknown name 'cafe\u0301'", { { "1:18-1:24", "here" } });
			expectDiagnosticLabels("typedef<struct> \u212aind { Kind value; }", Code::RecursiveStruct, "Recursive storage in struct '\u212aind'",
			                       { { "1:31-1:36", "Recursive storage in struct '\u212aind'" }, { "1:17-1:23", "declared here" } });
			expectError("using Tools: caf\u00e9, cafe\u0301;", Code::DuplicateImportSelection);
		}

		TEST (SemanticChecking, ReportsTheFirstRecursiveStoragePathInSourceOrder) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels("typedef<struct> Loop<T> { Other<T> value; }\ntypedef<struct> Other<T> { Loop<T>? value; }", Code::RecursiveStruct,
			                       "Recursive storage in struct 'Loop'",
			                       { { "2:37-2:42", "Recursive storage in struct 'Loop'" }, { "1:17-1:21", "declared here" } });
			expectDiagnosticLabels("typedef<struct> Root { Later zFirst, Earlier aSecond; }\ntypedef<struct> Later { Root closesFirst; }\n"
			                       "typedef<struct> Earlier { Root closesSecond; }",
			                       Code::RecursiveStruct, "Recursive storage in struct 'Root'",
			                       { { "2:30-2:41", "Recursive storage in struct 'Root'" }, { "1:17-1:21", "declared here" } });
		}

		TEST (SemanticChecking, RetainsWrittenArgumentsAndDeclarationSiteDefaults) {
			const CheckedProgram     cp_program = checkSource(R"(fn<int, bool> use(int helper) = pick(ok = true, n = helper);
fn<int> helper(int n) = n;
fn<int, bool> pick(int start ?: 2, int n, int extra ?: helper(n), bool ok) = extra, ok;
fn<int, bool> positional() = pick(4, false);
fn<int?> maybe(int? n ?: 7) = n;
fn<int?> supplied() = maybe(null);
fn<int?> omitted() = maybe();
)");
			const SymbolScope       &ss_globals = cp_program.units.front()->getGlobals();
			const Symbol            &sym_pick   = ss_globals.at("pick").front();
			const CallableSignature &cs_pick    = *std::get<const CallableSignature *>(sym_pick.declaration);
			const CallExpression    &ce_call    = dynamic_cast<const CallExpression &>(bodyExpression(ss_globals.at("use").front()));
			const ExpressionInfo    &ei_call    = cp_program.expressions.at(&ce_call);
			EXPECT_EQ(ei_call.symbol, &sym_pick);
			ASSERT_EQ(ei_call.argumentContract, &sym_pick);
			EXPECT_EQ(ei_call.parameterForArgument, (std::vector<std::size_t>{ 3, 1 }));
			EXPECT_EQ(ei_call.omittedParameters, (std::vector<std::size_t>{ 0, 2 }));
			EXPECT_EQ(ei_call.types, (ResultTypes{ ResolvedType(KInteger), ResolvedType(KBoolean) }));
			const CallableSignature &cs_use = *std::get<const CallableSignature *>(ss_globals.at("use").front().declaration);
			EXPECT_EQ(cp_program.expressions.at(ce_call.suppliedArguments[1].expression.get()).binding, &cs_use.parameters.front().name);
			const auto &ce_default = dynamic_cast<const CallExpression &>(*cs_pick.parameters[2].defaultValue);
			EXPECT_EQ(cp_program.expressions.at(&ce_default).symbol, &ss_globals.at("helper").front());
			EXPECT_EQ(cp_program.expressions.at(ce_default.suppliedArguments.front().expression.get()).binding, &cs_pick.parameters[1].name);
			const ExpressionInfo &ei_positional = cp_program.expressions.at(&bodyExpression(ss_globals.at("positional").front()));
			EXPECT_EQ(ei_positional.parameterForArgument, (std::vector<std::size_t>{ 1, 3 }));
			EXPECT_EQ(ei_positional.omittedParameters, ei_call.omittedParameters);
			EXPECT_TRUE(cp_program.expressions.at(&bodyExpression(ss_globals.at("supplied").front())).omittedParameters.empty());
			EXPECT_EQ(cp_program.expressions.at(&bodyExpression(ss_globals.at("omitted").front())).omittedParameters, (std::vector<std::size_t>{ 0 }));
		}

		TEST (SemanticChecking, UsesTheStaticParameterContractForMethodsAndConstruction) {
			const CheckedProgram  cp_program = checkSource(R"(typedef<class> Base(int n ?: 1) {
    pub virtual mt<int> read(int count ?: 2) = count;
}
typedef<class> Child : Base() {
    pub override mt<int> read(int renamed) = renamed;
}
fn<int> derived(Child child) = child.read();
fn<int> labeled(Child child) = child.read(count = 7);
fn<int> base(Base item) = item.read();
)");
			const SymbolScope    &ss_globals = cp_program.units.front()->getGlobals();
			const Symbol         &sym_base = ss_globals.at("Base").front(), &sym_child = ss_globals.at("Child").front();
			const Symbol         &sym_contract = sym_base.members.at("read").front(), &sym_override = sym_child.members.at("read").front();
			const ExpressionInfo &ei_derived = cp_program.expressions.at(&bodyExpression(ss_globals.at("derived").front()));
			EXPECT_EQ(ei_derived.symbol, &sym_override);
			EXPECT_EQ(ei_derived.argumentContract, &sym_contract);
			EXPECT_EQ(ei_derived.omittedParameters, (std::vector<std::size_t>{ 0 }));
			const ExpressionInfo &ei_labeled = cp_program.expressions.at(&bodyExpression(ss_globals.at("labeled").front()));
			EXPECT_EQ(ei_labeled.argumentContract, &sym_contract);
			EXPECT_EQ(ei_labeled.parameterForArgument, (std::vector<std::size_t>{ 0 }));
			EXPECT_TRUE(ei_labeled.omittedParameters.empty());
			EXPECT_EQ(cp_program.expressions.at(&bodyExpression(ss_globals.at("base").front())).symbol, &sym_contract);
			const auto           &cd_child  = dynamic_cast<const ClassDeclaration &>(*std::get<const TypeDeclaration *>(sym_child.declaration));
			const ExpressionInfo &ei_parent = cp_program.parentConstructors.at(&cd_child.parents.front());
			ASSERT_NE(ei_parent.argumentContract, nullptr);
			EXPECT_EQ(ei_parent.symbol, ei_parent.argumentContract);
			EXPECT_EQ(ei_parent.omittedParameters, (std::vector<std::size_t>{ 0 }));
			EXPECT_EQ(cp_program.declarations.at(ei_parent.argumentContract).owner, &sym_base);
		}

		TEST (SemanticChecking, ChecksDefaultsEvenWhenEveryCallSuppliesTheArgument) {
			using Code = cde::DiagnosticCode;
			expectError("fn f(int n ?: n) {}\nfn test() = f(2);", Code::InvalidParameterDefault);
			expectError("fn f(int n ?: later, int later) {}", Code::InvalidParameterDefault);
			expectError("fn f(int n ?: caller) {}\nfn test(int caller) = f();", Code::UnknownName);
			expectError("fn f(int n ?: if (true) { return 1; } else { 2; }) {}", Code::InvalidParameterDefault);
			expectError("fn f(int[] n, int x ?: if (true) { n[0] = 1;\n n[0]; } else { 0; }) {}", Code::InvalidParameterDefault);
			expectError("fn f(int n, int x ?: if (true) { int edit = { n++;\n return n; };\n edit; } else { 0; }) {}", Code::InvalidParameterDefault);
			EXPECT_NO_THROW(checkSource("fn f(int n, int x ?: if (true) { int read = { return n; };\n read; } else { 0; }) { n++; }"));
			expectError("fn f(int n ?: 1, int required) {}\nfn use() = f();", Code::InvalidArgumentBinding);
			expectError("fn<int> f(int<8> x) = 1;\nfn<int, bool> f(int<64> x, bool flag ?: true) = 2, flag;\nfn<int> use() = f(1);", Code::AmbiguousCall);
		}

		TEST (SemanticChecking, BindsOmittedBaseArgumentsInOpenAndClosedClasses) {
			const CheckedProgram     cp_program = checkSource(R"(typedef<interface> View {}
typedef<class> Base<T>(bool enabled) { pub Base(int tag ?: 1) : (tag != 0) {} }
typedef<class> Child<T> : View, Base<T> {}
typedef<class> Explicit : Base<int>() {}
fn use(Child<int> child) {}
)");
			const SymbolScope       &ss_globals = cp_program.units.front()->getGlobals();
			const Symbol            &sym_child = ss_globals.at("Child").front(), &sym_explicit = ss_globals.at("Explicit").front();
			const auto              &cd_child    = dynamic_cast<const ClassDeclaration &>(*std::get<const TypeDeclaration *>(sym_child.declaration));
			const auto              &cd_explicit = dynamic_cast<const ClassDeclaration &>(*std::get<const TypeDeclaration *>(sym_explicit.declaration));
			const ClassParentClause &cp_base     = cd_child.parents.at(1);
			const ExpressionInfo    &ei_open     = cp_program.parentConstructors.at(&cp_base);
			const ExpressionInfo    &ei_explicit = cp_program.parentConstructors.at(&cd_explicit.parents.front());
			const GenericInstance   &gi_child =
			    cp_program.instances.at({ .declaration = &sym_child, .receiver = std::nullopt, .arguments = { ResolvedType(KInteger) } });
			const ExpressionInfo &ei_closed = gi_child.body.parentConstructors.at(&cp_base);
			EXPECT_FALSE(cp_program.parentConstructors.contains(&cd_child.parents.front()));
			EXPECT_EQ(ei_open.symbol, ei_explicit.symbol);
			EXPECT_EQ(ei_open.argumentContract, ei_open.symbol);
			EXPECT_EQ(ei_open.omittedParameters, (std::vector<std::size_t>{ 0 }));
			EXPECT_TRUE(ei_open.parameterForArgument.empty());
			ASSERT_NE(ei_closed.instance, nullptr);
			EXPECT_EQ(ei_closed.instance, ei_explicit.instance);
			EXPECT_EQ(ei_closed.omittedParameters, ei_open.omittedParameters);

			using Code = cde::DiagnosticCode;
			for (const std::string s_base : { "Base", "Base()" }) {
				expectError("typedef<class> Base(int required);\ntypedef<class> Child : " + s_base + ";", Code::CallArity);
				EXPECT_NO_THROW(checkSource("typedef<class> Base {}\ntypedef<class> Child : " + s_base + ";"));
				expectError("typedef<class> Base(char tag) { pub Base(int x ?: 1) : ('i') {}\n pub Base(bool x ?: true) : ('b') {} }\n"
				            "typedef<class> Child : " +
				                s_base + ";",
				            Code::AmbiguousCall);
			}
			expectError("typedef<interface> View {}\ntypedef<class> Child : View();", Code::InvalidInterfaceHeader);
		}

		TEST (SemanticChecking, DistinguishesOrderedResultsEmptyAndNoncontinuingExpressions) {
			const CheckedProgram  cp_program = checkSource(R"(fn<int<8>, bool> choose(bool flag) = if (flag) { return 1, true; } else { 2, false; };
fn<int<8>, bool> exit(bool flag) = if (flag) { return choose(flag); } else { return 3, true; };
fn<int<8>, bool> list(bool flag) = if (flag) { return 1, true; } else { return 2, false; }, false;
fn noop() {}
fn empty() = noop();
fn<int> single() = 1;
fn<int<8>, bool> receive(bool flag) {
    def n, ok = choose(flag);
    n, ok = if (flag) { return n, ok; } else { 4, false; };
    return n, ok;
}
)");
			const SymbolScope    &ss_globals = cp_program.units.front()->getGlobals();
			const IfExpression   &ie_choose  = dynamic_cast<const IfExpression &>(bodyExpression(ss_globals.at("choose").front()));
			const ResultTypes    &v_expected = cp_program.declarations.at(&ss_globals.at("choose").front()).returns;
			const ExpressionInfo &ei_choose  = cp_program.expressions.at(&ie_choose);
			ASSERT_EQ(ei_choose.resultKind(), ResultKind::Multiple);
			EXPECT_EQ(ei_choose.types, v_expected);
			ASSERT_EQ(v_expected.size(), 2u);
			EXPECT_EQ(v_expected[0].spelling(), "int<8>");
			EXPECT_EQ(v_expected[1], ResolvedType(KBoolean));
			EXPECT_EQ(cp_program.expressions.at(&bodyExpression(ss_globals.at("empty").front())).resultKind(), ResultKind::Empty);
			EXPECT_EQ(cp_program.expressions.at(&bodyExpression(ss_globals.at("single").front())).resultKind(), ResultKind::Single);
			for (const std::string_view s_name : { "exit", "list" }) {
				const ExpressionInfo &ei_exit = cp_program.expressions.at(&bodyExpression(ss_globals.find(s_name)->second.front()));
				EXPECT_EQ(ei_exit.resultKind(), ResultKind::Never);
				EXPECT_TRUE(ei_exit.types.empty());
			}
			const CallableSignature &cs_receive = *std::get<const CallableSignature *>(ss_globals.at("receive").front().declaration);
			const auto              &bb_receive = std::get<BlockBody>(cs_receive.executableBody()->value);
			const auto              &bg_group   = dynamic_cast<const BindingGroupDeclaration &>(*bb_receive.statements[0]);
			EXPECT_EQ(cp_program.localTypes.at(&bg_group.targets[0].getToken()), v_expected[0]);
			EXPECT_EQ(cp_program.localTypes.at(&bg_group.targets[1].getToken()), v_expected[1]);
			const auto &ma_assign = dynamic_cast<const MultiAssignmentStatement &>(*bb_receive.statements[1]);
			EXPECT_EQ(cp_program.expressions.at(ma_assign.value.get()).types, v_expected);
		}

		TEST (SemanticChecking, ChecksArityAndEveryResultSlotEvenAfterAnExit) {
			using Code = cde::DiagnosticCode;
			expectError("fn<int, bool> f() = 1;", Code::ResultArity);
			expectError("fn<int, bool> f(bool b) = if (b) { 1, true; } else { 2; };", Code::BranchResultArity);
			EXPECT_NO_THROW(checkSource("fn<int, bool> f(bool b) = if (b) { 1, true; } else { 2, 3; };"));
			EXPECT_NO_THROW(checkSource("fn<int, bool> f() { return 1, 2; }"));
			expectError("fn<int, bool> f() = if (true) { 1, true; } else { 2, 3.0; };", Code::BranchTypeMismatch);
			expectError("fn<int, bool> f() { return 1, 2.0; }", Code::ReturnType);
			expectError("fn<int, int<8>> f() = if (true) { return 1, 2; } else { return 3, 4; }, 128;", Code::IntegerRange);
			expectError("fn f(bool b) = if (b) { 1, true; } else { 2, false; };", Code::ValueInVoid);
			expectError("fn noop() {}\nfn f() { def a, b = noop(); }", Code::VoidValue);
			expectError("fn<int, bool> pair() = 1, true;\nfn f() { def x = pair(); }", Code::MultipleResultsInScalar);
			EXPECT_NO_THROW(checkSource("fn<int> f(bool flag) { int a, int b = if (flag) { return 1; } else { return 2; };\n return a + b; }"));
			EXPECT_NO_THROW(checkSource("fn<int> f(bool flag, int x) { x = if (flag) { return 1; } else { return 2; }; }"));
		}

		TEST (SemanticChecking, CommitsOnlyTheSelectedOverloadInWrittenOrder) {
			const CheckedProgram     cp_program = checkSource(R"(fn consume(int<8> n) {}
fn consume(int<64> n) {}
fn<int, bool> pair() = 1, true;
fn<int, bool> run(bool flag) {
    consume(if (flag) { return pair(); } else { 1000; });
    return pair();
}
)");
			const SymbolScope       &ss_globals = cp_program.units.front()->getGlobals();
			const CallableSignature &cs_run     = *std::get<const CallableSignature *>(ss_globals.at("run").front().declaration);
			const auto              &bb_run     = std::get<BlockBody>(cs_run.executableBody()->value);
			const auto              &es_call    = dynamic_cast<const ExpressionStatement &>(*bb_run.statements.front());
			const auto              &ce_call    = dynamic_cast<const CallExpression &>(*es_call.expression);
			const ExpressionInfo    &ei_call    = cp_program.expressions.at(&ce_call);
			EXPECT_EQ(ei_call.symbol, &ss_globals.at("consume")[1]);
			const auto &ie_arg = dynamic_cast<const IfExpression &>(*ce_call.suppliedArguments.front().expression);
			EXPECT_EQ(cp_program.expressions.at(&ie_arg).types.front().width, 64u);
			const auto           &rs_return    = dynamic_cast<const ReturnStatement &>(*ie_arg.branches.front().statements.front());
			const ExpressionInfo &ei_forwarded = cp_program.expressions.at(rs_return.value.get());
			EXPECT_EQ(ei_forwarded.symbol, &ss_globals.at("pair").front());
			EXPECT_EQ(ei_forwarded.resultKind(), ResultKind::Multiple);
			using Code = cde::DiagnosticCode;
			expectError("fn use(int x, int<8> n) {}\nfn f(int? x) { if (x != null) { use(n = if (true) { x = null;\n 1; } else { 2; }, x = x); } }",
			            Code::NoMatchingCall);
			expectError("fn use(int<8> x) {}\nfn use(int<64> x) {}\nfn<int<8>> f(bool b) { use(if (b) { return 128; } else { 1; });\n return 2; }",
			            Code::IntegerRange);
			std::string s_nested = "0";
			for (std::size_t st_level = 0; st_level < 24; ++st_level) s_nested = "sum(1, " + s_nested + ")";
			EXPECT_NO_THROW(checkSource("fn<int> sum(int<8> n, int x) = x;\nfn<int> sum(int<8> n, bool flag) = 0;\nfn<int> use() = " + s_nested + ";"));
		}

		TEST (SemanticChecking, KeepsGuardedAndExitedArgumentPathsDistinct) {
			const CheckedProgram           cp_program = checkSource(R"(typedef<class> Counter { pub mt<int> count(int n) = n; }
fn<int?> read(Counter? value, bool flag) = value?.count(if (flag) { return 1; } else { return 2; });
)");
			const GuardedAccessExpression &ga_read =
			    dynamic_cast<const GuardedAccessExpression &>(bodyExpression(cp_program.units.front()->getGlobals().at("read").front()));
			const ExpressionInfo &ei_access = cp_program.expressions.at(&ga_read);
			EXPECT_EQ(ei_access.resultKind(), ResultKind::Single);
			ASSERT_EQ(ei_access.types.size(), 1u);
			EXPECT_EQ(ei_access.types.front().spelling(), "int?");
			const ExpressionInfo &ei_present = cp_program.expressions.at(ga_read.continuation.get());
			EXPECT_EQ(ei_present.resultKind(), ResultKind::Never);
			EXPECT_TRUE(ei_present.types.empty());
			ASSERT_NE(ei_present.argumentContract, nullptr);
			EXPECT_EQ(ei_present.argumentContract->name.getLexeme(), "count");
			using Code = cde::DiagnosticCode;
			expectError("typedef<class> C { pub mt<int, bool> pair() = 1, true; }\nfn f(C? c) { c?.pair(); }", Code::MultipleResultsInScalar);
			expectError("fn sink(int x) {}\nfn<int> f(bool b) { while (true) { sink(if (b) { break; } else { 3; }); } }", Code::MissingReturn);
			EXPECT_NO_THROW(checkSource(
			    "fn sink(int a, int b) {}\nfn<int> f(bool b) { while (true) { sink(if (b) { return 1; } else { return 2; }, if (b) { break; } else { 3; }); } }"));
			EXPECT_NO_THROW(checkSource(
			    "fn<int, bool> f(bool b) { while (true) { (if (b) { return 1, true; } else { return 2, false; }), if (b) { break; } else { true; }; } }"));
		}

		TEST (SemanticChecking, RetainsSelectedOverloadAndLexicalBinding) {
			const CheckedProgram     program = checkSource(R"(fn<int> entry(int x) = choose(second = x, first = 1);
fn<bool> choose(bool first, bool second) = first;
fn<int> choose(int first, int second) = entry(second);
)");
			const SymbolScope       &globals = program.units.front()->getGlobals();
			const CallableSignature &entry   = *std::get<const CallableSignature *>(globals.at("entry")[0].declaration);
			const auto              &call    = dynamic_cast<const CallExpression &>(*std::get<ExpressionBody>(entry.executableBody()->value).expression);
			const ExpressionInfo    &result  = program.expressions.at(&call);
			EXPECT_EQ(result.symbol, &globals.at("choose")[1]);
			EXPECT_EQ(result.types, ResultTypes{ ResolvedType(KInteger) });
			EXPECT_EQ(result.parameterForArgument, (std::vector<std::size_t>{ 1, 0 }));
			EXPECT_EQ(program.expressions.at(call.suppliedArguments[0].expression.get()).binding, &entry.parameters[0].name);
		}

		TEST (SemanticChecking, PreservesCompoundTypeSpellingsDuringResolution) {
			const CheckedProgram   cp_program = checkSource(R"(fn<unsigned int<8>> first(unsigned int<8>?[] values) = values[0] ?: 0;
fn<unsigned int<8>> use() = first([42 -> unsigned int<8>, null]);
)");
			const Symbol          &sym_first  = cp_program.units.front()->getGlobals().at("first").front();
			const DeclarationInfo &di_first   = cp_program.declarations.at(&sym_first);
			ASSERT_EQ(di_first.parameters.size(), 1u);
			ASSERT_EQ(di_first.returns.size(), 1u);
			EXPECT_EQ(di_first.parameters.front().spelling(), "unsigned int<8>?[]");
			EXPECT_EQ(di_first.returns.front().spelling(), "unsigned int<8>");
		}

		TEST (SemanticChecking, MatchesExactContextualOptionalAndGenericArguments) {
			EXPECT_NO_THROW(checkSource(R"(fn<int> take(int x) = x;
fn<bool> take(int<8> x) = true;
fn<int> withDefault(int step ?: 1, int x) = step + x;
fn<T> first<T>(T[] values) = values[0];
fn<int> entry() = withDefault(take(first([42])));
fn<bool> narrow() = take(1 -> int<8>);
)"));
			using Code = cde::DiagnosticCode;
			expectError("fn f(int x) {}\nfn<int> f(int y) = 1;", Code::DuplicateFunction);
			expectError("fn f(int<8> x) {}\nfn f(int<16> x) {}\nfn run() = f(1);", Code::AmbiguousCall);
			expectError("fn f(int x) {}\nfn run() = f(true);", Code::NoMatchingCall);
			expectError("fn f(int x) {}\nfn run() = f();", Code::CallArity);
			expectError("fn f(int x,int y) {}\nfn run() = f(y=1,2);", Code::InvalidArgumentBinding);
			expectError("fn<int> run() = missing();", Code::UnknownName);
		}

		TEST (SemanticChecking, ChecksBodiesScopesAssignmentsAndAllReturnPaths) {
			using Code = cde::DiagnosticCode;
			EXPECT_NO_THROW(checkSource(R"(fn<int,int> pair(int x) = x,x;
fn<int> run(int n) {
    int a, int b = pair(n);
    if (a > 0) { return b; } else { return a; }
}
)"));
			expectError("fn<int> run(bool condition) { if (condition) { return 1; } }", Code::MissingReturn);
			expectError("fn<int> run() { return 42; return missing; }", Code::UnknownName);
			expectError("fn<int> run() = true;", Code::ReturnType);
			expectError("fn run() { def local = later;\ndef later = 1; }", Code::UnknownName);
			expectError("fn run() { if (true) { def x = 1; }\ndef y = x; }", Code::UnknownName);
			expectError("fn run(final int x) { x = 2; }", Code::ImmutableBinding);
			expectError("fn run() { def x := 1;\nx++; }", Code::ImmutableBinding);
			expectError("fn run() { int x = true; }", Code::TypeMismatch);
			expectError("fn run() { if (1) {} }", Code::NonBooleanCondition);
			expectError("fn run() { break; }", Code::InvalidLoopJump);
			expectError("fn<Missing> run() = 1;", Code::UnsupportedType);
		}

		TEST (SemanticChecking, ReadsOuterBindingsInShadowingInitializers) {
			EXPECT_NO_THROW(checkSource(R"(fn<int> read(int[] cells, bool grouped) {
    if (grouped) {
        int cells, int next = cells[0], cells[1];
        return cells + next;
    } else {
        int cells = cells[0];
        return cells;
    }
})"));
		}

		TEST (SemanticChecking, ChecksInferredFunctionLocalSignatures) {
			using Code               = cde::DiagnosticCode;
			const std::string source = "fn<int> addOne(int n) = n + 1;\n";
			expectError(source + "fn use() { def f = addOne; f(); }", Code::CallArity);
			expectError(source + "fn use() { def f = addOne; f(\"wrong\"); }", Code::TypeMismatch);
			expectError(source + "fn use() { def f = addOne; f(n = 41); }", Code::InvalidArgumentBinding);
			expectError(source + "fn use() { def f = addOne; f<int>(41); }", Code::GenericArity);
			expectError(source + "fn use() { def f := addOne; f = addOne; }", Code::ImmutableBinding);
			expectError(source + "fn other(int first, int second) {} fn use() { def f = addOne; f = other; }", Code::TypeMismatch);
			expectError(source + "fn<string> other(int n) = \"text\"; fn use() { def f = addOne; f = other; }", Code::TypeMismatch);
			expectError(source + "fn<bool> use() { def f = addOne; return f == addOne; }", Code::IncomparableTypes);
			expectError(source + "fn<int> addOne(bool flag) = 1; fn use() { def f = addOne; }", Code::FunctionValue);
			expectError("fn<T> identity<T>(T x) = x; fn use() { def f = identity; }", Code::FunctionValue);
			expectError(source + "fn use() { int addOne = 0; addOne(41); }", Code::NotCallable);
		}

		TEST (SemanticChecking, ChecksDeferredReturnsAndProducesNoValueForVoidReads) {
			const CheckedProgram     cp_program = checkSource(R"(fn cleanup() {}
fn use(bool early) {
    void later := { if (early) return; return cleanup(); };
    later;
    return later;
}
fn<int> typed() { int later = { return 3; }; return later; }
fn empty() { void first, second = {}; first; second; }
)");
			const Symbol            &sym_use    = cp_program.units.front()->getGlobals().at("use").front();
			const CallableSignature &cs_use     = *std::get<const CallableSignature *>(sym_use.declaration);
			const auto              &bb_body    = std::get<BlockBody>(cs_use.executableBody()->value);
			const auto              &bd_later   = dynamic_cast<const BindingDeclaration &>(*bb_body.statements.at(0));
			const auto              &es_read    = dynamic_cast<const ExpressionStatement &>(*bb_body.statements.at(1));
			const auto              &rs_return  = dynamic_cast<const ReturnStatement &>(*bb_body.statements.at(2));
			EXPECT_EQ(cp_program.localTypes.at(&bd_later.name), ResolvedType(KVoid));
			EXPECT_EQ(cp_program.expressions.at(bd_later.initializer.get()).resultKind(), ResultKind::Empty);
			for (const Expression *e_read : { es_read.expression.get(), rs_return.value.get() }) {
				const ExpressionInfo &ei_read = cp_program.expressions.at(e_read);
				EXPECT_EQ(ei_read.binding, &bd_later.name);
				EXPECT_EQ(ei_read.resultKind(), ResultKind::Empty);
			}

			using Code = cde::DiagnosticCode;
			expectError("fn use() { def later = { return 1; }; }", Code::BlockReturnTypeRequired);
			expectError("fn use() { void later = { return 1; }; }", Code::ValueInVoid);
			expectError("fn use() { int later = { return; }; }", Code::ReturnValueRequired);
			expectError("fn use() { int later = {}; }", Code::MissingReturn);
			expectError("fn<int> use() { void later = { return; }; later; }", Code::MissingReturn);
			expectError("fn use() { void later = {}; def value = later; }", Code::VoidValue);
			expectError("fn take(int n) {}\nfn use() { void later = {}; take(later); }", Code::NoMatchingCall);
			for (const std::string s_use : { "later()", "later(1)", "later<int>()" })
				expectError("fn use() { int later = { return 1; }; " + s_use + "; }", Code::NotCallable);
			for (const std::string s_write : { "later = 1;", "later += 1;", "later++;", "other, later = 2, 1;" })
				expectError("fn use(int other) { int later = { return 1; }; " + s_write + " }", Code::BlockAssignment);
		}

		TEST (SemanticChecking, AppliesDeferredWritesOnlyWhenTheBindingIsRead) {
			const std::string s_source = "fn<usize> use(string? text) { if (text == null) return 0; void clear = { text = null; }; ";
			EXPECT_NO_THROW(checkSource(s_source + "return text::size; }"));
			expectError(s_source + "clear; return text::size; }", cde::DiagnosticCode::NullablePayloadAccess);
			const std::string s_delete = "typedef<class> Item { pub def<int> value = 1; }\n"
			                             "fn<int> use(Item item) { void destroy = { item::delete; }; ";
			EXPECT_NO_THROW(checkSource(s_delete + "return item.value; }"));
			expectError(s_delete + "destroy; return item.value; }", cde::DiagnosticCode::DeletedClassAccess);
		}

		TEST (SemanticChecking, RecordsEachNamedDeferredResultByPosition) {
			const CheckedProgram     cp_program  = checkSource("fn<bool,int> f(){int n, string _, bool ok={return 1,\"value\",true;};return ok,n;}");
			const CallableSignature &cs_function = *std::get<const CallableSignature *>(cp_program.units.front()->getGlobals().at("f").front().declaration);
			const auto              &bb_body     = std::get<BlockBody>(cs_function.executableBody()->value);
			const auto              &bg_group    = dynamic_cast<const BindingGroupDeclaration &>(*bb_body.statements.at(0));
			const auto              &fb_block    = dynamic_cast<const FunctionBlockExpression &>(*bg_group.initializer);
			const Token             &t_number = bg_group.targets.at(0).getToken(), &t_flag = bg_group.targets.at(2).getToken();
			ASSERT_EQ(cp_program.deferredBindings.size(), 2u);
			EXPECT_EQ(cp_program.deferredBindings.at(&t_number).block, &fb_block);
			EXPECT_EQ(cp_program.deferredBindings.at(&t_flag).block, &fb_block);
			EXPECT_EQ(cp_program.deferredBindings.at(&t_number).resultIndex, 0u);
			EXPECT_EQ(cp_program.deferredBindings.at(&t_flag).resultIndex, 2u);
			const auto &rs_return  = dynamic_cast<const ReturnStatement &>(*bb_body.statements.at(1));
			const auto &rl_results = dynamic_cast<const ResultListExpression &>(*rs_return.value);
			EXPECT_EQ(cp_program.expressions.at(rl_results.values.at(0).get()).binding, &t_flag);
			EXPECT_EQ(cp_program.expressions.at(rl_results.values.at(1).get()).binding, &t_number);
			EXPECT_EQ(cp_program.localTypes.at(&t_number), ResolvedType(KInteger));
			EXPECT_EQ(cp_program.localTypes.at(&t_flag), ResolvedType(KBoolean));
			using Code = cde::DiagnosticCode;
			expectError("fn f(){int a, bool b={return 1,true;};b=false;}", Code::BlockAssignment);
			expectError("fn f(){int a, bool b={return true,1;};}", Code::ReturnType);
			EXPECT_NO_THROW(checkSource("fn f(){int a, bool b=1,true;b=false;}"));
		}

		TEST (SemanticChecking, AppliesGroupedDeferredWritesOnEveryRead) {
			using Code                 = cde::DiagnosticCode;
			const std::string s_source = "fn<usize> use(string? text){if(text==null)return 0;\nint a, bool b={text=null;return 1,true;};\n";
			EXPECT_NO_THROW(checkSource(s_source + "return text::size;}"));
			for (const std::string s_reads : { "a", "b", "a;text=\"restored\";a", "a;text=\"restored\";b" })
				expectError(s_source + s_reads + ";return text::size;}", Code::NullablePayloadAccess);
			expectError(s_source + "void nested={b;};nested;return text::size;}", Code::NullablePayloadAccess);
			const std::string s_loop =
			    "fn<usize> use(string? text,bool again){if(text==null)return 0;\nwhile(again){int _, bool b={text=null;return 1,true;};\n";
			EXPECT_NO_THROW(checkSource(s_loop + "}\nreturn text::size;}"));
			expectError(s_loop + "b;}\nreturn text::size;}", Code::NullablePayloadAccess);
		}

		TEST (SemanticChecking, TracksOwnershipOfTheSelectedDeferredResult) {
			using Code                   = cde::DiagnosticCode;
			const std::string s_function = "typedef<class> Item {pub def<int> value=1;}\nfn<int> use(Item x,Item y){";
			const std::string s_pair     = s_function + "Item a, Item b={return x,y;};";
			expectError(s_pair + "b::delete;return y.value;}", Code::DeletedClassAccess);
			EXPECT_NO_THROW(checkSource(s_pair + "b::delete;return x.value;}"));
			expectError(s_pair + "b;y=x;b::delete;return x.value;}", Code::DeletedClassAccess);
			const std::string s_delete = s_function + "int a, bool b={x::delete;return 1,true;};";
			EXPECT_NO_THROW(checkSource(s_delete + "return x.value;}"));
			expectError(s_delete + "b;return x.value;}", Code::DeletedClassAccess);
			expectError(s_function + "int destroy={x::delete;return 1;};int _, bool ok={return destroy,true;};ok;return x.value;}", Code::DeletedClassAccess);
		}

		TEST (SemanticChecking, EnforcesMemberVisibilityAndSpecializesReceiverTypes) {
			EXPECT_NO_THROW(checkSource(R"(pub typedef<class> Box<T>(def<T> item) {
    pub mt<T> get() = self.item;
    mt<T> other(Box<T> box) = box.item;
}
fn<int> use(Box<int> box) = box.get();
)"));
			using Code = cde::DiagnosticCode;
			expectError("pub typedef<struct> S { int x; }\nfn<int> leak(S s) = s.x;", Code::PrivateClassMember);
			expectError("typedef<class> C { mt<int> read() = 1; }\nfn<int> leak(C c) = c.read();", Code::PrivateClassMember);
			expectError("pub typedef<enum> E { pub A, B; }\nfn<E> leak() = E.B;", Code::PrivateClassMember);
			expectError("pub typedef<class> C { typedef<struct> Hidden {} }\nfn use(C.Hidden h) {}", Code::PrivateNestedType);
			expectError("typedef<class> C { pub mt<int> pick(bool x) = 1;\nmt<int> pick(int x) = x; }\nfn<int> leak(C c) = c.pick(2);",
			            Code::PrivateClassMember);
		}

		TEST (SemanticChecking, ChecksPositionalFieldVisibilityInsideAndOutsideTheDeclaringStruct) {
			const std::string    s_account   = R"(pub typedef<struct> Account {
    pub int id, int balance;
    pub mt<Account> withBalance(int amount) = {self.id, amount};
}
)";
			const CheckedProgram cp_program  = checkSource(s_account);
			const Symbol        &sym_account = cp_program.units.front()->getGlobals().at("Account").front();
			const Expression    &e_literal   = bodyExpression(sym_account.members.at("withBalance").front());
			const ResultTypes   &v_types     = cp_program.expressions.at(&e_literal).types;
			ASSERT_EQ(v_types.size(), 1u);
			EXPECT_EQ(v_types.front().declaration, &sym_account);

			expectDiagnosticLabels(s_account + "fn<Account> make() = {7, 100};", cde::DiagnosticCode::PrivateClassMember, "'balance' is private",
			                       { { "5:26-5:29", "'balance' is private" }, { "2:21-2:28", "declared here" } });
		}

		TEST (SemanticChecking, ChecksFieldWritesNullableGuardsLoopsAndMultiResultAssignments) {
			EXPECT_NO_THROW(checkSource(R"(typedef<struct> Point { pub int x; }
fn<int,int> pair(int n) = n, n;
fn<int> sum(Point? point, int[] items) {
    if (point == null) return 0;
    def total = point.x;
    for (def n <- items) total += n;
    def a,b = pair(total);
    a,b = pair(b);
    while (a > 0) { a--; }
    return b;
}
)"));
			using Code = cde::DiagnosticCode;
			expectError("fn run(final int[] items) { items[0] = 1; }", Code::ImmutableBinding);
			expectError("typedef<enum> E { pub First; }\nfn run() { E.First = E.First; }", Code::InvalidFieldTarget);
			expectError("fn<int> bad(int? n) { if (n != null) { n = null;\nreturn n; }\nreturn 0; }", Code::ReturnType);
			expectError("fn<int,int> pair() = 1, 2;\nfn run() { def a,b,c = pair(); }", Code::ReceptionArity);
		}

		TEST (SemanticChecking, LabelsRangeCounterAnnotationsThatDifferFromTheEndpoint) {
			using Code                   = cde::DiagnosticCode;
			const std::string s_bool     = "Range counter must match endpoint type int, found bool";
			const std::string s_nullable = "Range counter must match endpoint type int, found int?";
			const std::string s_width    = "Range counter must match endpoint type float<16>, found float";
			expectDiagnosticLabels("fn f(Range<int> xs) {\n    for (bool n <- xs) {}\n}", Code::InvalidForLoop, s_bool, { { "2:10-2:14", s_bool } }, STANDARD_LIBRARY);
			expectDiagnosticLabels("fn f(Range<int> xs) {\n    for (int? n <- xs; n++) {}\n}", Code::InvalidForLoop, s_nullable,
			                       { { "2:10-2:14", s_nullable } }, STANDARD_LIBRARY);
			expectDiagnosticLabels("fn f() {\n    for (bool n <- 0..3) {}\n}", Code::InvalidForLoop, s_bool, { { "2:10-2:14", s_bool } }, STANDARD_LIBRARY);
			expectDiagnosticLabels("fn<Range<float<16>>> bounds() = 0.0..1.0;\nfn f() {\n    for (float n <- bounds()) {}\n}", Code::InvalidForLoop, s_width,
			                       { { "3:10-3:15", s_width } }, STANDARD_LIBRARY);
			expectError("fn f(Range<unsigned int<8>> xs) { for (int<8> n <- xs) {} }", Code::InvalidForLoop, STANDARD_LIBRARY);
		}

		TEST (SemanticChecking, AppliesExactCounterTypesOnlyToRangeIteration) {
			EXPECT_NO_THROW(checkSource(R"(typedef<struct> Cursor { pub operator ..(int last) -> int[] = [0, last]; }
fn f(Range<int<8>> bounds, int[] values, Cursor cursor) {
    for (int<8> n <- bounds) {}
    for (def n <- bounds) { int<8> copy = n; }
    for (bool n <- cursor..2) {}
    for (int? n <- values) {}
})", {}, STANDARD_LIBRARY));
			EXPECT_NO_THROW(checkSource("using std::collections; using namespace std; fn f(List<int> xs) { for (bool n <- xs) {} }", {}, STANDARD_LIBRARY));
		}

		TEST (SemanticChecking, LabelsTheAssignedValueForArrayAndFieldWrites) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels("fn f(int[] items) {\n    items[0] = false;\n}", Code::InvalidArray, "Array element requires 'int', got 'bool'",
			                       { { "2:16-2:21", "here" } });
			expectDiagnosticLabels("typedef<class> Item {pub operator +(int rhs) -> bool = false;}\nfn f(Item[] a){a[0]+=1;}", Code::InvalidArray,
			                       "Array element requires 'Item', got 'bool'", { { "2:22-2:23", "here" } });
			expectDiagnosticLabels("typedef<class> Bag(pub def<int[]> items) {}\nfn f(Bag bag){bag.items[0]=false;}", Code::InvalidStructField,
			                       "Field assignment requires 'int', got 'bool'", { { "2:28-2:33", "field use here" } });
			expectError("fn f(final int[] items) { items[0] = false; }", Code::InvalidArray);
			expectError("fn f(int<8>[] items) { items[0] = 128; }", Code::IntegerRange);
			expectError("fn f(int[] items) { items[false] = false; }", Code::InvalidIndex);
			EXPECT_NO_THROW(checkSource("fn f(int<8>[] items) { items[0] = 127; }"));
		}

		TEST (SemanticChecking, InfersArrayArgumentsBeforeChargingGenericDependencies) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels("typedef<class> Branch<T>(T v) {pub mt grow(T v){Branch::new([v]);}}", Code::GenericTemplateDependencyLimit,
			                       "Generic template analysis dependency limit exceeded (64)",
			                       { { "1:49-1:65", "this application exceeds the generic resource limit" },
			                         { "1:16-1:22", "generic template declared here" } });
			expectDiagnosticLabels("fn grow<T>(T v){grow<_>([v]);}", Code::GenericTemplateDependencyLimit,
			                       "Generic template analysis dependency limit exceeded (64)",
			                       { { "1:21-1:24", "this application exceeds the generic resource limit" }, { "1:4-1:8", "generic template declared here" } });
			EXPECT_NO_THROW(checkSource("typedef<class> Branch<T>(T[] seed){pub mt grow(T v){Branch::new([v]);}}"));
			EXPECT_NO_THROW(checkSource("fn use<X>(X value) {}\nfn wrap<T>(T value){use([[value]]);}\nfn nullable(int? value){use([value]);}"));
			expectError("fn wrap<T>(T value){def local=[value];}", Code::ExplicitNullableType);
			expectError("fn use<X>(X value) {}\nfn f(){use([]);}", Code::GenericInferenceFailed);
		}

		TEST (SemanticChecking, ResolvesBodyNamesInDeclarationOrderBeforeCheckingOperands) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels("fn f(){true + false;missing;}", Code::UnknownName, "Unknown name 'missing'", { { "1:21-1:28", "here" } });
			expectDiagnosticLabels("fn z(){later;}\nfn a(){earlier;}", Code::UnknownName, "Unknown name 'later'", { { "1:8-1:13", "here" } });
			expectDiagnosticLabels("fn f(int n,int[] a){true + false;def x=1;def x=2;}", Code::DuplicateBinding,
			                       "Binding 'x' is already declared in this scope",
			                       { { "1:38-1:39", "first declared here" }, { "1:46-1:47", "declared again here" } });
			expectDiagnosticLabels("fn f(final int n){n=missing;}", Code::ImmutableBinding, "Cannot reassign final parameter 'n'",
			                       { { "1:16-1:17", "final parameter declared here" }, { "1:19-1:20", "reassigned here" } });
			expectError("fn z(){true+false;}\nfn a(){bool x=0;}", Code::BinaryOperands);
			expectError("using std::system; fn f(){std::exit<int>(missing);}", Code::GenericArity, STANDARD_LIBRARY);
			expectError("fn f(int n){n.absent(x=other,x=2);}", Code::UnknownName);
			expectError("typedef<class> C {pub mt f(){self.absent(x=other,x=2);}}", Code::UnknownMember);
		}

		TEST (SemanticChecking, EnforcesReceiversAndVisibilityForTypeFunctions) {
			using Code               = cde::DiagnosticCode;
			const std::string action = "typedef<class> Action { pub fn make() {} pub mt run() {} fn hidden() {} } ";
			const std::string hint   = "Call the type function as Action.make(...)";
			expectDiagnosticLabels(action + "\nfn f(Action a) { a.make(); }", Code::UnknownMember, hint, { { "2:20-2:24", hint } });
			expectError(action + "fn f() { Action.run(); }", Code::UnknownMember);
			expectError(action + "fn f() { Action.hidden(); }", Code::PrivateClassMember);
			expectError(action + "typedef<class> Child : Action {} fn f() { Child.make(); }", Code::UnknownMember);
			expectError(action + "fn f() { make(); }", Code::UnknownName);
			expectError("typedef<class> A { fn<self> bad() = self; }", Code::ReceiverOutsideMethod);
			expectError("fn<self> bad() = 1;", Code::ReceiverOutsideMethod);
			expectError("typedef<class> A<T> { mt<self<int>> bad() = self; }", Code::InvalidGenericArgument);
			expectError("typedef<class> A(def<int> n) { fn<int> bad() = n; }", Code::UnknownName);
			expectError("typedef<interface> I { fn f() {} }", Code::FunctionInType);
			expectError("typedef<class> A { state<void> On { fn f() {} } }", Code::FunctionInType);
			expectError("typedef<class> A { pub virtual fn f() {} }", Code::ExpectedToken);
			expectError("typedef<class> A { fn f() {} fn f() {} }", Code::DuplicateFunction);
			expectError("typedef<struct> A { fn f() = interop<C>(\"f\"); }", Code::InvalidCBinding);
			expectError("typedef<struct> A { pub fn<int> fresh() = new(7); } fn f() { def callback = A.fresh; }", Code::InvalidHeapOwnership);
		}

		TEST (SemanticChecking, ReportsTheBaseClauseOfTheRepeatedClassApplication) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels("typedef<class> Z : I, X() {}\ntypedef<class> X : Z() {}\ntypedef<interface> I {}", Code::InvalidClassMember,
			                       "Inheritance cycle involving 'Z'", { { "1:23-1:24", "class member here" } });
			expectDiagnosticLabels("typedef<class> Z<T> : A<int> {}\ntypedef<class> A<T> : Z<T> {}", Code::InvalidClassMember,
			                       "Inheritance cycle involving 'A'", { { "2:23-2:24", "class member here" } });
			expectDiagnosticLabels("typedef<class> Z<T> : A<T[]> {}\ntypedef<class> A<T> : Z<T> {}", Code::GenericTemplateDependencyLimit,
			                       "Generic template analysis dependency limit exceeded (64)",
			                       { { "2:23-2:27", "this application exceeds the generic resource limit" },
			                         { "1:16-1:17", "generic template declared here" },
			                         { "1:23-1:29", "dependency 2: 'A' required here" } });
			expectError("typedef<class> Seed<S> : Grow<int> {}\ntypedef<class> Grow<T> : Grow<T[]> {}", Code::GenericDependencyLimit);
			expectDiagnosticLabels("typedef<class> P<X,Y> {}\ntypedef<class> G<X> : G<P<X,X>> {}", Code::GenericTemplateDependencyLimit,
			                       "Generic template analysis dependency limit exceeded (64)",
			                       { { "2:25-2:31", "this application exceeds the generic resource limit" },
			                         { "1:16-1:17", "generic template declared here" },
			                         { "2:16-2:17", "dependency 1: 'G' required here" },
			                         { "2:23-2:32", "dependency 2: 'G' required here" } });
		}

		TEST (SemanticChecking, LabelsTheClosingInterfaceParentAndOnlyTheEdgesOnItsCycle) {
			using Code = cde::DiagnosticCode;
			expectDiagnosticLabels(
			    "typedef<interface> Root : Good, Left {}\ntypedef<interface> Good {}\ntypedef<interface> Left : Right {}\ntypedef<interface> Right : Left {}",
			    Code::InterfaceInheritanceCycle, "Interface inheritance cycle involving 'Left'",
			    { { "4:28-4:32", "parent closes this cycle" }, { "3:20-3:24", "interface declared here" }, { "3:27-3:32", "parent on the cycle" } });
			expectDiagnosticLabels(
			    "typedef<interface> Z<T> : A<T[]> {}\ntypedef<interface> A<T> : Z<T> {}", Code::InterfaceInheritanceCycle,
			    "Interface inheritance cycle involving 'Z'",
			    { { "2:27-2:31", "parent closes this cycle" }, { "1:20-1:21", "interface declared here" }, { "1:27-1:33", "parent on the cycle" } });
			EXPECT_NO_THROW(
			    checkSource("typedef<interface> Top {}\ntypedef<interface> L : Top {}\ntypedef<interface> R : Top {}\ntypedef<interface> Bottom : L, R {}"));
		}

		TEST (SemanticChecking, DistinguishesPrivateInterfaceOverridesFromInheritedPrivateMethods) {
			using Code                          = cde::DiagnosticCode;
			const std::string s_interface       = "typedef<interface> Readable { pub mt<int> read(); }\n";
			const std::string s_privateOverride = s_interface + R"(typedef<class> Base(int n) : Readable {
    pub Base() : (0) {}
    override mt<int> read() = 1;
}
)";
			const std::string s_child           = "typedef<interface> Other { pub mt<int> read(); }\ntypedef<class> Child : Base(), Other {}";
			const std::string s_invalid         = "Interface implementation requires pub and matching ordered result types";
			for (const std::string &s_source : { s_privateOverride, s_privateOverride + s_child }) {
				expectDiagnosticLabels(s_source, Code::InvalidInterfaceOverride, s_invalid, { { "4:22-4:26", s_invalid }, { "1:43-1:47", "declared here" } });
			}

			const std::string s_missing = "Missing implementation of 'read'";
			expectDiagnosticLabels(s_interface + R"(typedef<class> Base(int n) {
    pub Base() : (0) {}
    mt<int> read() = 1;
}
typedef<class> Child : Base(), Readable {})",
			                       Code::MissingInterfaceImplementation, s_missing, { { "6:16-6:21", s_missing }, { "1:43-1:47", "declared here" } });
		}

		TEST (SemanticChecking, ChecksInheritedOverloadsAndGenericBounds) {
			EXPECT_NO_THROW(checkSource(R"(typedef<interface> Readable { pub mt<int> read(); }
typedef<class> Base(int seed) : Readable {
    pub Base() : (0) {}
    pub virtual mt<int> read() = 1;
    pub mt<int> read(int x) = x;
}
typedef<class> Derived : Base { pub override mt<int> read() = 2; }
fn<int> through<T: Readable>(T x) = x.read();
fn<int> check(Derived d) = through(d) + d.read(3) + d.read();
)"));
			using Code = cde::DiagnosticCode;
			expectError("fn<T> choose<T>(T x) = x;\nfn<U> choose<U>(U y) = y;", Code::DuplicateFunction);
			expectError("typedef<interface> I {}\nfn<T> constrained<T:I>(T x) = x;\nfn<int> wrong() = constrained(1);", Code::UnsatisfiedGenericBound);
			expectError("typedef<class> A : B;\ntypedef<class> B : A;", Code::InvalidClassMember);
			expectError("typedef<interface> I { pub mt<int> get(); }\ntypedef<class> C : I;", Code::MissingInterfaceImplementation);
			expectError("typedef<interface> I { pub mt<int> get(); }\ntypedef<class> C : I { mt<int> get() = 0; }", Code::IncompatibleInterfaceRequirement);
			expectError("typedef<interface> I { pub mt<int> get(); }\ntypedef<class> C : I { pub mt<bool> get() = true; }",
			            Code::IncompatibleInterfaceRequirement);
		}

		TEST (SemanticChecking, ChecksOperatorsConstructorsAndStatePayloads) {
			EXPECT_NO_THROW(checkSource(R"(typedef<class> Counter(def<int> n) {
    pub Counter() : (0) {}
    pub operator +(int delta) = self.n + delta;
    operator []?(int i) = true;
    pub operator []=(int i, int value) { self.n = value; }
    pub default(0) state On;
    pub state<void> ::clear();
}
typedef<state<int>> On for Counter { pub mt clear() { self -> On(1); } }
fn<int> work() {
    def c = Counter::new();
    c[0] = 3;
    c -> On(2);
    c::clear();
    return c + 2;
}
)"));
			using Code = cde::DiagnosticCode;
			EXPECT_NO_THROW(checkSource("typedef<class> Box(int x);\nfn<Box> make() = Box::new(1);"));
			const std::string nested = "pub typedef<class> Outer { typedef<class> Inner(pub def<int> n); pub fn<int> read() = Inner::new(7).n; }";
			EXPECT_NO_THROW(checkSource(nested));
			expectError(nested + "\nfn<int> leak() = Outer.Inner::new(1).n;", Code::PrivateNestedType);
			expectError("typedef<class> Hidden;\npub { typedef<class> Box(Hidden value); }", Code::PrivateGenericSignature);
			expectDiagnosticLabels("pub typedef<class> Box(int x, int y) {\n    Box(bool enabled) : (0, 0) {}\n}\nfn<Box> make() = Box::new(1);",
			                       Code::PrivateClassMember, "Constructor of 'Box' is private",
			                       { { "4:23-4:26", "private constructor used here" }, { "2:5-2:8", "private constructor declared here" } });
			expectError("typedef<class> Lamp { state Missing; }", Code::InvalidStateAttachment);
			expectError("typedef<class> C { pub default(0) state<int> On {} }\nfn bad(C c) { c -> On(); }", Code::InvalidStatePayload);
		}

		TEST (SemanticChecking, DelegatesToThePrimaryAndKeepsOrdinaryConstructorOverloads) {
			const CheckedProgram  cp_program    = checkSource(R"(typedef<class> Counter(def<int<8>> seed) {
    pub Counter(bool flag) : (1) { self.seed = 2; }
    Counter(int number) : (number -> int<8>) {}
}
fn<Counter> make() = Counter::new(true);
)");
			const SymbolScope    &ss_globals    = cp_program.units.front()->getGlobals();
			const Symbol         &sym_counter   = ss_globals.at("Counter").front();
			const auto           &cd_counter    = dynamic_cast<const ClassDeclaration &>(*std::get<const TypeDeclaration *>(sym_counter.declaration));
			const auto           &cd_secondary  = std::get<ConstructorDeclaration>(cd_counter.members.front().value);
			const ExpressionInfo &ei_delegation = cp_program.expressions.at(&cd_secondary.delegation);
			ASSERT_NE(ei_delegation.symbol, nullptr);
			EXPECT_EQ(ei_delegation.symbol, cp_program.declarations.at(&sym_counter).primaryConstructor);
			const auto *pcd_primary =
			    dynamic_cast<const PrimaryConstructorDeclaration *>(std::get<const CallableSignature *>(ei_delegation.symbol->declaration));
			ASSERT_NE(pcd_primary, nullptr);
			EXPECT_EQ(pcd_primary->owner.get(), &cd_counter);
			EXPECT_EQ(ei_delegation.parameterForArgument, (std::vector<std::size_t>{ 0 }));
			const ExpressionInfo &ei_argument = cp_program.expressions.at(cd_secondary.delegation.suppliedArguments.front().expression.get());
			ASSERT_EQ(ei_argument.types.size(), 1u);
			EXPECT_EQ(ei_argument.types.front().width, 8u);

			const CallableSignature &cs_make     = *std::get<const CallableSignature *>(ss_globals.at("make").front().declaration);
			const Expression        &e_creation  = *std::get<ExpressionBody>(cs_make.executableBody()->value).expression;
			const ExpressionInfo    &ei_creation = cp_program.expressions.at(&e_creation);
			ASSERT_NE(ei_creation.symbol, nullptr);
			EXPECT_EQ(std::get<const CallableSignature *>(ei_creation.symbol->declaration), &cd_secondary);
		}

		TEST (SemanticChecking, ClassHeaderFieldsAreFinalAndPrivateByDefault) {
			using Code            = cde::DiagnosticCode;
			const std::string box = "typedef<class> Box(pub int first, pub { int second, int third }, int secret) { "
			                        "pub mt<int> total() = secret + self.secret; } ";
			expectError(box + "fn<int> read(Box box) = box.secret;", Code::PrivateClassMember);
			expectError(box + "typedef<class> Child : Box(1, 2, 3, 4) { mt<int> read() = secret; }", Code::PrivateClassMember);
			expectError(box + "fn update(Box box) { box.first = 1; }", Code::ImmutableBinding);
			expectError(box + "fn update(Box box) { box.third++; }", Code::ImmutableBinding);
			expectError("typedef<class> Box(int value) { mt change() { value += 1; } }", Code::ImmutableBinding);
			expectError("typedef<class> Box(int value) { Box() : (0) { self.value = 1; } }", Code::ImmutableBinding);
			expectError("typedef<class> Box(int value) { def<int> value = 1; }", Code::DuplicateDeclaration);
			expectError("typedef<class> Box(int value, pub { int value });", Code::DuplicateDeclaration);
		}

		TEST (SemanticChecking, FinalHeaderFieldsProtectInlineStorageAndBorrows) {
			using Code            = cde::DiagnosticCode;
			const std::string box = "typedef<struct> Row { pub int n; } typedef<class> Box(pub { Row row, int[] cells }); ";
			expectError(box + "fn update(Box box) { box.row.n = 1; }", Code::ImmutableBinding);
			expectError(box + "fn update(Box box) { box.cells[0]++; }", Code::ImmutableBinding);
			expectError(box + "fn update() { Box::new({1}, [2]).cells.append(3); }", Code::ImmutableBinding);
			expectError(box + "fn set(int& n) { n = 1; } fn update(Box box) { set(box.row.n); }", Code::InvalidStorageReference);
			expectError(box + "fn update(Box box) { def p = &box.cells[0]; *p = 0; }", Code::ImmutableBinding);
		}

		TEST (SemanticChecking, ReadsFieldsInDeclarationOrderAndKeepsOtherInstancesIndependent) {
			const CheckedProgram         cp_program = checkSource(R"(typedef<class> Base(pub def<int> inherited) { pub Base() : (1) {} }
typedef<class> Sample(int seed, def<int> offset ?: seed, def<Sample> other) : Base {
    def<int> z = seed + self.offset;
    def<int> a = z + self.z;
    def<int> total = self.inherited + other.last + self.other.read();
    def<int> last = 1;
    mt<int> read() = self.last;
}
)");
			const Symbol                &sym_sample = cp_program.units.front()->getGlobals().at("Sample").front();
			const Symbol                &sym_z      = sym_sample.members.at("z").front();
			const ClassFieldDeclaration &cfd_a      = *std::get<const ClassFieldDeclaration *>(sym_sample.members.at("a").front().declaration);
			const auto                  &be_sum     = dynamic_cast<const BinaryExpression &>(*cfd_a.initializer);
			EXPECT_EQ(cp_program.expressions.at(be_sum.left.get()).symbol, &sym_z);
			EXPECT_EQ(cp_program.expressions.at(be_sum.right.get()).symbol, &sym_z);
		}

		TEST (SemanticChecking, ChecksTheReceiverDuringConstructorDefaultsAndDelegation) {
			using Code = cde::DiagnosticCode;
			expectError("typedef<class> C(def<int> x ?: self.x);", Code::PartialClassInstance);
			expectError("typedef<class> C(def<int> x) { C(float y) : (self.x) {} }", Code::PartialClassInstance);
			expectError("typedef<class> Base(int x);\ntypedef<class> C(def<int> x) : Base(self.x);", Code::PartialClassInstance);
			expectError("typedef<class> C(def<int> x ?: if (true) { return; } else { 1; });", Code::InvalidParameterDefault);
			EXPECT_NO_THROW(checkSource("fn<int> seed() = 1;\ntypedef<class> C(def<int> x ?: seed()) { mt<bool> seed() = false; }"));
		}

		TEST (SemanticChecking, RestrictsUsesOfTheInstanceDuringFieldInitialization) {
			using Code = cde::DiagnosticCode;
			expectError("typedef<class> C { def<int> a = b;\ndef<int> b = 1; }", Code::PartialClassInstance);
			expectError("typedef<class> C { def<int> a = self.a; }", Code::PartialClassInstance);
			expectError("fn<int> take(C c) = 1;\ntypedef<class> C { def<int> x = take(self); }", Code::PartialClassInstance);
			expectError("typedef<class> C { def<int> a = read();\nmt<int> read() = 1; }", Code::PartialClassInstance);
			expectError("typedef<class> C { def<int> a = self.read();\nmt<int> read() = 1; }", Code::PartialClassInstance);
			expectError("typedef<class> C { def<int> a = 1;\ndef<int> b = if (true) { a = 2; a; } else { 0; }; }", Code::PartialClassInstance);
			expectError("typedef<class> C(def<int[1]> a) { def<int> x = if (true) { self.a[0] = 9; self.a[0]; } else { 0; }; }", Code::PartialClassInstance);
			expectError(
			    "typedef<class> Other(pub def<int> n);\ntypedef<class> C(def<Other> other) { def<int> x = if (true) { self.other.n = 2; 1; } else { 0; }; }",
			    Code::PartialClassInstance);
			expectError("typedef<struct> S { pub mt<int> read() = 1; }\ntypedef<class> C(def<S> s) { def<int> x = self.s.read(); }",
			            Code::PartialClassInstance);
			expectError("typedef<class> C { def<int> x = if (true) { return; } else { 0; }; }", Code::PartialClassInstance);
			EXPECT_NO_THROW(checkSource(R"(typedef<class> C {
    default state<void> Ready {}
    def<bool> ready = self is Ready;
    def<int> first = if (true) { int local := { return 1; }; local; } else { 0; };
}
)"));
		}

		TEST (SemanticChecking, ResolvesUpdatesAndDistinguishesStateTypeAndValueTests) {
			const CheckedProgram checked = checkSource(R"(typedef<class> Meter(def<int> n) {
    pub operator +=(int amount) { self.n += amount; }
    pub operator ++() { self.n++; }
    pub default state<void> Ready {}
}
fn<bool> test(Meter m) {
    m += 3;
    m++;
    m -> Ready;
    def range = 1 .. 3;
    return m is Ready && m is Meter && 2 is range;
}
)", {}, STANDARD_LIBRARY);
			EXPECT_EQ(checked.writes.size(), 2u);
			EXPECT_EQ(checked.valueTests.size(), 1u);
			using Code = cde::DiagnosticCode;
			expectError("typedef<class> C { default state<void> Hidden {} }\nfn<bool> bad(C c) = c is Hidden;", Code::PrivateClassMember);
			expectError("fn<bool> bad(int n) = 3 is n;", Code::InvalidRangeMembership);
			expectError("fn<int> bad(int? n) = n -> int;", Code::NullablePayloadAccess);
		}

		TEST (SemanticChecking, InfersClassArgumentsAndResolvesBoundConstructors) {
			EXPECT_NO_THROW(checkSource(R"(typedef<class> Cell<T>(def<T> item, int unused) {
    pub Cell(T value) : (value, 0) {}
}
fn<T> construct<T: new(int value)>(int value) = T::new(value);
fn<Cell<int>> inferred() = Cell::new(5);
fn<Cell<int>> factory() = construct<Cell<int>>(5);
)"));
			expectError("typedef<class> Hidden { Hidden(int value) : () {} }\nfn<T> make<T: new(int value)>() = T::new(1);\nfn<Hidden> run() = make<Hidden>();",
			            cde::DiagnosticCode::UnsatisfiedGenericBound);
		}

		TEST (SemanticChecking, ChecksGroupedBindingsAndTheirDeclaredTypes) {
			EXPECT_NO_THROW(checkSource(R"(fn<int> private() {
    int<8> a,b = 1;
    a,b = 2;
    def x, y = a, b;
    while (true) {
        return (x + y) -> int;
        break;
    }
}
)"));
			expectError("fn run() { int a, int b = 1; }", cde::DiagnosticCode::ReceptionAnnotations);
			expectError("fn run() { int a,b = 1, 2; }", cde::DiagnosticCode::ReceptionAnnotations);
		}

	}
}
