// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <type_traits>
#include <variant>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/function_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/source_unit.hpp>
#include <ast/stmt/statements.hpp>
#include <cde/diagnostic_code.hpp>
#include <cde/syntax_exception.hpp>
#include <lexer/lexer.hpp>
#include <parser/parser.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

#include "ast/decl/struct_declaration.hpp"

namespace cloth {
	namespace {

		static_assert(!std::is_copy_constructible_v<Parser> && !std::is_copy_assignable_v<Parser>);
		static_assert(!std::is_move_constructible_v<Parser> && !std::is_move_assignable_v<Parser>);

		TEST (ParserPrecedence, PowerBindsBeforeUnaryMinus) {
			Lexer            l_lexer("fn<int> value() = -2 ** 2;");
			Parser           p_parser(l_lexer);
			const SourceUnit su_unit = p_parser.parse();

			ASSERT_EQ(su_unit.declarations.size(), 1u);
			const auto *fd_function = dynamic_cast<const FunctionDeclaration *>(su_unit.declarations.front().get());
			ASSERT_NE(fd_function, nullptr);
			const ExpressionBody *eb_body = std::get_if<ExpressionBody>(&fd_function->body.value);
			ASSERT_NE(eb_body, nullptr);

			const auto *ue_minus = dynamic_cast<const UnaryExpression *>(eb_body->expression.get());
			ASSERT_NE(ue_minus, nullptr) << "Expected unary minus at the root of -2 ** 2";
			EXPECT_EQ(ue_minus->op.getOperator(), OMinus);
			const auto *be_power = dynamic_cast<const BinaryExpression *>(ue_minus->operand.get());
			ASSERT_NE(be_power, nullptr);
			EXPECT_EQ(be_power->op.getOperator(), OMulMul);

			const auto *il_base     = dynamic_cast<const IntegerLiteral *>(be_power->left.get());
			const auto *il_exponent = dynamic_cast<const IntegerLiteral *>(be_power->right.get());
			ASSERT_NE(il_base, nullptr);
			ASSERT_NE(il_exponent, nullptr);
			EXPECT_EQ(il_base->value, IntegerValue{ 2 });
			EXPECT_EQ(il_exponent->value, IntegerValue{ 2 });
		}

		TEST (ParserPrecedence, IsConsumesTheRangeButLeavesLogicalOperatorsOutside) {
			Parser           parser{ Lexer("fn<bool> check() = n is low + 1..=high << 1 && ready;") };
			const SourceUnit unit     = parser.parse();
			const auto      &function = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.front());
			const auto      &body     = std::get<ExpressionBody>(function.body.value);
			const auto      &both     = dynamic_cast<const BinaryExpression &>(*body.expression);
			EXPECT_EQ(both.op.getOperator(), OAnd);
			const auto &test = dynamic_cast<const BinaryExpression &>(*both.left);
			EXPECT_EQ(test.op.getLexeme(), toString(KIs));
			const auto &range = dynamic_cast<const BinaryExpression &>(*test.right);
			EXPECT_EQ(range.op.getOperator(), ORangeInclusive);
			EXPECT_EQ(dynamic_cast<const BinaryExpression &>(*range.left).op.getOperator(), OPlus);
			EXPECT_EQ(dynamic_cast<const BinaryExpression &>(*range.right).op.getOperator(), OShiftLeft);
		}

		TEST (ParserPrecedence, PreservesComparisonsThatResembleTypedBindings) {
			Lexer            l_lexer("fn probe() { left < middle > right, tail; }");
			Parser           p_parser(l_lexer);
			const SourceUnit su_unit     = p_parser.parse();
			const auto      &fd_function = dynamic_cast<const FunctionDeclaration &>(*su_unit.declarations.front());
			const auto      &bb_body     = std::get<BlockBody>(fd_function.body.value);
			ASSERT_EQ(bb_body.statements.size(), 1u);
			const auto &es_statement = dynamic_cast<const ExpressionStatement &>(*bb_body.statements.front());
			const auto &rl_results   = dynamic_cast<const ResultListExpression &>(*es_statement.expression);
			ASSERT_EQ(rl_results.values.size(), 2u);
			const auto &be_comparison = dynamic_cast<const BinaryExpression &>(*rl_results.values.front());
			EXPECT_EQ(be_comparison.op.getOperator(), OGreater);
		}

		TEST (ParserPrecedence, ParsesBitwiseAndAtStatementStartAndAfterACast) {
			Lexer            l_lexer("fn probe() { a & b; n -> int & mask; }");
			Parser           p_parser(l_lexer);
			const SourceUnit su_unit     = p_parser.parse();
			const auto      &fd_function = dynamic_cast<const FunctionDeclaration &>(*su_unit.declarations.front());
			const auto      &bb_body     = std::get<BlockBody>(fd_function.body.value);
			ASSERT_EQ(bb_body.statements.size(), 2u);

			const auto &es_plain = dynamic_cast<const ExpressionStatement &>(*bb_body.statements[0]);
			const auto &be_plain = dynamic_cast<const BinaryExpression &>(*es_plain.expression);
			EXPECT_EQ(be_plain.op.getOperator(), OAmpersand);
			EXPECT_EQ(dynamic_cast<const NameExpression &>(*be_plain.left).name.getLexeme(), "a");
			EXPECT_EQ(dynamic_cast<const NameExpression &>(*be_plain.right).name.getLexeme(), "b");

			const auto &es_mask = dynamic_cast<const ExpressionStatement &>(*bb_body.statements[1]);
			const auto &be_mask = dynamic_cast<const BinaryExpression &>(*es_mask.expression);
			EXPECT_EQ(be_mask.op.getOperator(), OAmpersand);
			const auto &ce_cast = dynamic_cast<const CastExpression &>(*be_mask.left);
			EXPECT_EQ(ce_cast.target.getName().getLexeme(), "int");
			EXPECT_EQ(dynamic_cast<const NameExpression &>(*ce_cast.operand).name.getLexeme(), "n");
			EXPECT_EQ(dynamic_cast<const NameExpression &>(*be_mask.right).name.getLexeme(), "mask");
		}

		TEST (ParserPrecedence, DistinguishesShiftOperatorsFromClosingTypeArguments) {
			Parser           parser(Lexer("fn<int<8>> half(int<8> x) = f<int<8>>(x)>>1; "
			                              "fn mask() = a | b ^ c & d == e << f + g; "
			                              "fn cast(int n) = n -> int<8>>>1;"));
			const SourceUnit unit       = parser.parse();
			const auto       expression = [&] (std::size_t index) -> const BinaryExpression       &{
				const auto &function = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.at(index));
				return dynamic_cast<const BinaryExpression &>(*std::get<ExpressionBody>(function.body.value).expression);
			};
			const auto &shift = expression(0);
			EXPECT_EQ(shift.op.getOperator(), OShiftRight);
			EXPECT_EQ(shift.op.getSpan().endCol - shift.op.getSpan().startCol, 2u);
			EXPECT_NE(dynamic_cast<const CallExpression *>(shift.left.get()), nullptr);
			const BinaryExpression *level = &expression(1);
			for (const auto expected : { OPipe, OCaret, OAmpersand, OEqual, OShiftLeft }) {
				EXPECT_EQ(level->op.getOperator(), expected);
				level = dynamic_cast<const BinaryExpression *>(level->right.get());
				ASSERT_NE(level, nullptr);
			}
			EXPECT_EQ(level->op.getOperator(), OPlus);
			EXPECT_EQ(expression(2).op.getOperator(), OShiftRight);
			EXPECT_NE(dynamic_cast<const CastExpression *>(expression(2).left.get()), nullptr);
			for (const char *source : { "fn f() = x > > y;", "fn f() = x >\n> y;", "fn f() = x > /* gap */ > y;" }) {
				Parser separated{ Lexer(source) };
				EXPECT_THROW(separated.parse(), cde::SyntaxException);
			}
		}

		TEST (ParserDeclarations, SuggestsADeclarationForABareLoopVariable) {
			Parser parser{ Lexer("fn f() {\n    int i = 2;\n    for (i <- i..=5) {}\n}") };
			try {
				parser.parse();
				FAIL() << "Expected a loop variable declaration";
			} catch (const cde::SyntaxException &error) {
				EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedToken);
				EXPECT_EQ(error.getSourceLabels().front().span.toString(), "3:10-3:11");
				ASSERT_TRUE(error.getGuidance());
				EXPECT_NE(error.getGuidance()->find("def i"), std::string::npos);
			}
		}

		TEST (ParserDeclarations, RejectsBracketedLocalTypesAndMisplacedOverrideModifiers) {
			for (const char *s_source :
			     { "fn f() { def<int> x = 1; }", "fn f() { for (def<int> i <- 0..2) {} }", "typedef<class> C { override: pub mt f() {} }",
			       "typedef<class> C { override pub mt f() {} }", "typedef<class> C { pub override: mt f() {} }" }) {
				SCOPED_TRACE(s_source);
				Lexer  l_lexer(s_source);
				Parser p_parser(l_lexer);
				EXPECT_THROW(p_parser.parse(), cde::SyntaxException);
			}
		}

		TEST (ParserPrecedence, DistinguishesPointerLayersDereferencesAndBinaryOperators) {
			Lexer            lexer("fn probe(int& x) { int** pp = &p; **pp = *p ** 2; a ** b; a * (*p); n -> int * scale; a && b; }");
			Parser           parser(lexer);
			const SourceUnit unit = parser.parse();
			const auto      &fn   = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.front());
			EXPECT_EQ(fn.parameters.front().type.getSpelling(), "int&");
			const auto &body = std::get<BlockBody>(fn.body.value).statements;
			ASSERT_EQ(body.size(), 6u);
			const auto &binding = dynamic_cast<const BindingDeclaration &>(*body[0]);
			if (!binding.type) FAIL() << "Expected an explicit pointer type";
			EXPECT_EQ(binding.type->getSpelling(), "int**");
			EXPECT_EQ(dynamic_cast<const UnaryExpression &>(*binding.initializer).op.getOperator(), OAmpersand);
			const auto &write = dynamic_cast<const IndirectWriteStatement &>(*body[1]);
			const auto &outer = dynamic_cast<const UnaryExpression &>(*write.target);
			const auto &inner = dynamic_cast<const UnaryExpression &>(*outer.operand);
			EXPECT_EQ(outer.op.getOperator(), OMul);
			EXPECT_EQ(inner.op.getOperator(), OMul);
			EXPECT_EQ(outer.op.getSpan().endCol, inner.op.getSpan().startCol);
			const auto &power = dynamic_cast<const BinaryExpression &>(*write.value);
			EXPECT_EQ(power.op.getOperator(), OMulMul);
			EXPECT_EQ(dynamic_cast<const UnaryExpression &>(*power.left).op.getOperator(), OMul);
			const auto binary = [&] (std::size_t index) -> const BinaryExpression & {
				return dynamic_cast<const BinaryExpression &>(*dynamic_cast<const ExpressionStatement &>(*body[index]).expression);
			};
			EXPECT_EQ(binary(2).op.getOperator(), OMulMul);
			EXPECT_EQ(binary(3).op.getOperator(), OMul);
			EXPECT_EQ(binary(4).op.getOperator(), OMul);
			EXPECT_NE(dynamic_cast<const CastExpression *>(binary(4).left.get()), nullptr);
			EXPECT_EQ(binary(5).op.getOperator(), OAnd);
		}

		TEST (ParserSemicolons, DereferenceWritesRequireATerminator) {
			Lexer  lexer("fn probe() { *p = 4 }");
			Parser parser(lexer);
			try {
				parser.parse();
				FAIL() << "Expected a missing semicolon";
			} catch (const cde::SyntaxException &error) {
				EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedSemicolon);
				ASSERT_EQ(error.getSourceLabels().size(), 1u);
				EXPECT_EQ(error.getSourceLabels().front().span.toString(), "1:20-1:20");
			}
		}

		TEST (ParserPrecedence, PreservesTheCallInACompoundAssignmentTarget) {
			Lexer            lexer("fn f() { slot(n) += 1; }");
			Parser           parser(lexer);
			const SourceUnit unit  = parser.parse();
			const auto      &fn    = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.front());
			const auto      &write = dynamic_cast<const IndirectWriteStatement &>(*std::get<BlockBody>(fn.body.value).statements.front());
			EXPECT_EQ(dynamic_cast<const CallExpression &>(*write.target).name.getLexeme(), "slot");
			ASSERT_NE(write.compound, nullptr);
			EXPECT_EQ(write.compound->left, write.target);
			EXPECT_EQ(write.compound->right, write.value);
		}

		TEST (ParserDeclarations, PreservesNullabilityAtEachPointerLayer) {
			Lexer            lexer("fn f(int*? a, int?* b, int*?* c, int?*?& slot) { int**? chain = null; }");
			Parser           parser(lexer);
			const SourceUnit unit = parser.parse();
			const auto      &fn   = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.front());
			ASSERT_EQ(fn.parameters.size(), 4u);
			EXPECT_EQ(fn.parameters[0].type.getSpelling(), "int*?");
			EXPECT_EQ(fn.parameters[1].type.getSpelling(), "int?*");
			EXPECT_EQ(fn.parameters[2].type.getSpelling(), "int*?*");
			EXPECT_EQ(fn.parameters[3].type.getSpelling(), "int?*?&");
			EXPECT_TRUE(fn.parameters[3].type.isReference());
			const auto &body = std::get<BlockBody>(fn.body.value).statements;
			const auto &decl = dynamic_cast<const BindingDeclaration &>(*body.front());
			if (!decl.type) FAIL() << "Expected an explicit pointer type";
			EXPECT_EQ(decl.type->getSpelling(), "int**?");
			const auto &layers = decl.type->getPointerLayers();
			ASSERT_EQ(layers.size(), 2u);
			EXPECT_FALSE(layers.front().nullable);
			EXPECT_TRUE(layers.back().nullable);
		}

		TEST (ParserDeclarations, QualifiesTheTargetOfEachPointer) {
			Lexer            lexer("fn f(const int* p, final const int?*? maybe, int* const* pp) { const unsigned int<8>*? const**?& slot = p; }");
			Parser           parser(lexer);
			const SourceUnit unit = parser.parse();
			const auto      &fn   = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.front());
			ASSERT_EQ(fn.parameters.size(), 3u);
			EXPECT_EQ(fn.parameters[0].type.getSpelling(), "const int*");
			EXPECT_EQ(fn.parameters[0].type.getSpan().toString(), "1:6-1:16");
			EXPECT_FALSE(fn.parameters[1].isMutable());
			EXPECT_EQ(fn.parameters[1].type.getSpelling(), "const int?*?");
			EXPECT_EQ(fn.parameters[2].type.getSpelling(), "int* const*");
			const auto &body = std::get<BlockBody>(fn.body.value).statements;
			const auto &decl = dynamic_cast<const BindingDeclaration &>(*body.front());
			if (!decl.type) FAIL() << "Expected a qualified pointer binding";
			EXPECT_EQ(decl.type->getSpelling(), "const unsigned int<8>*? const**?&");
			const auto &layers = decl.type->getPointerLayers();
			ASSERT_EQ(layers.size(), 3u);
			EXPECT_TRUE(layers[0].readOnlyTarget);
			EXPECT_TRUE(layers[0].nullable);
			EXPECT_TRUE(layers[1].readOnlyTarget);
			EXPECT_FALSE(layers[1].nullable);
			EXPECT_FALSE(layers[2].readOnlyTarget);
			EXPECT_TRUE(layers[2].nullable);
			for (const std::string type : { "const int", "const int&", "int* const", "int* const&" }) {
				SCOPED_TRACE(type);
				Lexer  invalid("fn f(" + type + " p) {}");
				Parser candidate(invalid);
				EXPECT_THROW(candidate.parse(), cde::SyntaxException);
			}
		}

		TEST (ParserSemicolons, StorageBorrowsRequireATerminator) {
			for (const std::string source :
			     { "fn f() { int*? p = null }", "fn f(int? x) { int?& alias = x }", "fn f(int?* p) { *p = null }", "fn f(int x) { const int*? p = &x }",
			       "fn f(Box box) { int& field = box.value }", "fn f(int[] items) { int& cell = items[0] }", "fn f(int[] items) { def p := &items[0] }",
			       "fn f() { int n { .constraint = 0..3 } = 1; int& alias = n }", "fn f() { slot(n) = 1 }", "fn f() { slot(n) += 1 }", "fn f() { slot(n)++ }",
			       "fn f() { slot(n)-- }" }) {
				SCOPED_TRACE(source);
				Lexer  lexer(source);
				Parser parser(lexer);
				try {
					parser.parse();
					FAIL() << "Expected a missing semicolon";
				} catch (const cde::SyntaxException &error) {
					EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedSemicolon);
					ASSERT_EQ(error.getSourceLabels().size(), 1u);
					const std::string insertion = "1:" + std::to_string(source.rfind(" }") + 1);
					EXPECT_EQ(error.getSourceLabels().front().span.toString(), insertion + "-" + insertion);
				}
			}
		}

		TEST (ParserSemicolons, BorrowedResultsRequireATerminator) {
			for (const std::string source : { "fn<int*> same(int* p) = p", "fn<int&> slot(int& n) = n" }) {
				SCOPED_TRACE(source);
				Lexer  lexer(source);
				Parser parser(lexer);
				try {
					parser.parse();
					FAIL() << "Expected a missing semicolon";
				} catch (const cde::SyntaxException &error) {
					EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedSemicolon);
					ASSERT_EQ(error.getSourceLabels().size(), 1u);
					EXPECT_EQ(error.getSourceLabels().front().span.toString(), "1:26-1:26");
				}
			}
		}

		TEST (ParserDeclarations, ParsesAReferenceResultWithAPlaceExpression) {
			Lexer            lexer("fn<int&> slot(int& n) = n;");
			Parser           parser(lexer);
			const SourceUnit unit = parser.parse();
			const auto      &fn   = dynamic_cast<const FunctionDeclaration &>(*unit.declarations.front());
			ASSERT_EQ(fn.returnTypes.size(), 1u);
			EXPECT_TRUE(fn.returnTypes.front().isReference());
			EXPECT_EQ(fn.returnTypes.front().getSpelling(), "int&");
			const auto &body = std::get<ExpressionBody>(fn.body.value);
			EXPECT_EQ(dynamic_cast<const NameExpression &>(*body.expression).name.getLexeme(), "n");
		}

		TEST (ParserDeclarations, ReportsMissingInitializerForUnambiguousTypedLocals) {
			for (const char *s_declaration : { "Wibble x", "Outer.Item? value", "int<12> n", "Item[2] items", "Box<T> box, bool ok" }) {
				SCOPED_TRACE(s_declaration);
				Lexer  l_lexer(std::string("fn f() { ") + s_declaration + "; }");
				Parser p_parser(l_lexer);
				try {
					p_parser.parse();
					FAIL() << "Expected a missing initializer";
				} catch (const cde::SyntaxException &error) {
					EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedToken);
					EXPECT_EQ(error.getMessage(), "Expected '=' or ':=', found ';'");
				}
			}
		}

		TEST (ParserDeclarations, PlacesVirtualBetweenVisibilityAndTheMethodKeyword) {
			Lexer            l_lexer("typedef<class> C {\n    pub virtual mt f() {}\n}");
			Parser           p_parser(l_lexer);
			const SourceUnit su_unit   = p_parser.parse();
			const auto      &cd_class  = dynamic_cast<const ClassDeclaration &>(*su_unit.declarations.at(0));
			const auto      &md_method = std::get<MethodDeclaration>(cd_class.members.at(0).value);
			ASSERT_TRUE(md_method.virtualPrefix);
			EXPECT_EQ(md_method.virtualPrefix->toString(), "2:9-2:16");
			EXPECT_EQ(md_method.getSpan().toString(), "2:5-2:26");

			for (const char *s_source :
			     { "typedef<class> C { virtual: pub mt f() {} }", "typedef<class> C { virtual pub mt f() {} }", "typedef<class> C { pub virtual: mt f() {} }",
			       "typedef<class> C { pub virtual override mt f() {} }", "typedef<class> C { pub override virtual mt f() {} }" }) {
				SCOPED_TRACE(s_source);
				Lexer  l_invalid(s_source);
				Parser p_invalid(l_invalid);
				EXPECT_THROW(p_invalid.parse(), cde::SyntaxException);
			}
		}

		TEST (ParserDeclarations, RecordsInitialStateModifiersOnDeclarationsAndAttachments) {
			Lexer            l_lexer(R"(typedef<class> Lamp {
    pub default state<void> Ready {}
}
typedef<class> Meter {
    pub default(1) state Busy;
}
pub typedef<state<int>> Busy for Meter {}
)");
			Parser           p_parser(l_lexer);
			const SourceUnit su_unit  = p_parser.parse();
			const auto      &cd_lamp  = dynamic_cast<const ClassDeclaration &>(*su_unit.declarations.at(0));
			const auto      &ns_ready = dynamic_cast<const NestedStateDeclaration &>(*std::get<StateClassMemberPtr>(cd_lamp.members.at(0).value));
			ASSERT_TRUE(ns_ready.initial);
			EXPECT_FALSE(ns_ready.initial->payload);
			EXPECT_EQ(ns_ready.initial->span.toString(), "2:9-2:16");
			EXPECT_EQ(ns_ready.getSpan().toString(), "2:5-2:37");

			const auto &cd_meter = dynamic_cast<const ClassDeclaration &>(*su_unit.declarations.at(1));
			const auto &sa_busy  = dynamic_cast<const StateAttachmentDeclaration &>(*std::get<StateClassMemberPtr>(cd_meter.members.at(0).value));
			ASSERT_TRUE(sa_busy.initial);
			ASSERT_TRUE(sa_busy.initial->payload);
			EXPECT_EQ(sa_busy.initial->payload->getSpan().toString(), "5:17-5:18");
			EXPECT_EQ(sa_busy.initial->span.toString(), "5:9-5:19");
			EXPECT_EQ(sa_busy.getSpan().toString(), "5:5-5:30");

			const auto &busy = dynamic_cast<const TopLevelStateDeclaration &>(*su_unit.declarations.at(2));
			if (!busy.visibility) FAIL() << "Expected an explicit pub on the state declaration";
			EXPECT_EQ(busy.visibility->getSpan().toString(), "7:1-7:4");
			EXPECT_EQ(busy.getSpan().toString(), "7:1-7:42");
		}

		TEST (ParserDeclarations, RejectsMisplacedInitialStateModifiers) {
			for (const char *s_member :
			     { "default: state<void> Ready {}", "default: (1) pub state Busy;", "pub default: state<void> Ready {}", "default pub state<void> Ready {}",
			       "default(1) pub state Busy;", "pub default mt read() {}", "pub default state<int> ::read();" }) {
				SCOPED_TRACE(s_member);
				Lexer  l_lexer(std::string("typedef<class> C { ") + s_member + " }");
				Parser p_parser(l_lexer);
				EXPECT_THROW(p_parser.parse(), cde::SyntaxException);
			}
		}
	}
}
