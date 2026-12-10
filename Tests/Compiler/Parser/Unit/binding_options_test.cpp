// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>
#include <string>
#include <vector>

#include <ast/decl/function_declaration.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/source_unit.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <cde/diagnostic_code.hpp>
#include <cde/syntax_exception.hpp>
#include <lexer/lexer.hpp>
#include <parser/parser.hpp>
#include <token/token.hpp>

namespace cloth {
	namespace {

		std::vector<StatementPtr> parseBody (const std::string &source) {
			const SourceUnit program  = Parser(Lexer(source)).parse();
			const auto      &function = dynamic_cast<const FunctionDeclaration &>(*program.declarations.at(0));
			return std::get<BlockBody>(function.body.value).statements;
		}

		TEST (ParserParameters, RecordsVariadicElementTypesAndEllipsisSpans) {
			const auto  source     = Parser(Lexer("fn f(int... a, int[] b, int[2]... c, final int?... d) {}")).parse();
			const auto &parameters = dynamic_cast<const FunctionDeclaration &>(*source.declarations.at(0)).parameters;
			ASSERT_EQ(parameters.size(), 4u);
			ASSERT_TRUE(parameters[0].type.ellipsis());
			EXPECT_EQ(parameters[0].type.ellipsis()->toString(), "1:9-1:12");
			EXPECT_FALSE(parameters[1].type.ellipsis());
			EXPECT_EQ(parameters[2].type.getSpelling(), "int[2]...");
			EXPECT_EQ(parameters[3].type.getSpelling(), "int?...");
			EXPECT_FALSE(parameters[3].isMutable());
		}

		TEST (ParserBindingOptions, RecordsDottedNamesRangesAndSourceSpans) {
			const auto statements = parseBody("fn f() {\n"
			                                  "int retries { .constraint = 0..4 } = 2;\n"
			                                  "float opacity {\n"
			                                  "    .constraint = 0.0..=1.0\n"
			                                  "} := 0.75;\n"
			                                  "int constraint = retries;\n}");
			ASSERT_EQ(statements.size(), 3u);
			const auto &retries = dynamic_cast<const BindingDeclaration &>(*statements[0]);
			ASSERT_EQ(retries.options.size(), 1u);
			const BindingOption &option = retries.options.front();
			EXPECT_TRUE(retries.isMutable);
			EXPECT_EQ(option.name.getLexeme(), "constraint");
			EXPECT_EQ(option.name.getSpan().toString(), "2:16-2:26");
			EXPECT_EQ(option.span.toString(), "2:15-2:33");
			EXPECT_EQ(dynamic_cast<const BinaryExpression &>(*option.value).op.getOperator(), ORange);
			EXPECT_EQ(dynamic_cast<const IntegerLiteral &>(*retries.initializer).token.getLexeme(), "2");

			const auto &opacity = dynamic_cast<const BindingDeclaration &>(*statements[1]);
			ASSERT_EQ(opacity.options.size(), 1u);
			EXPECT_FALSE(opacity.isMutable);
			EXPECT_EQ(opacity.options[0].span.toString(), "4:5-4:28");
			const auto &range = dynamic_cast<const BinaryExpression &>(*opacity.options[0].value);
			EXPECT_EQ(range.op.getOperator(), ORangeInclusive);
			EXPECT_EQ(dynamic_cast<const FloatingPointLiteral &>(*range.right).token.getLexeme(), "1.0");
			const auto &plain = dynamic_cast<const BindingDeclaration &>(*statements[2]);
			EXPECT_EQ(plain.name.getType(), TokenType::Identifier);
			EXPECT_EQ(plain.name.getLexeme(), "constraint");
			EXPECT_TRUE(plain.options.empty());
		}

		TEST (ParserBindingOptions, SeparatesEntriesFromWrappedMembersAndQualifiedTypes) {
			const auto  statements = parseBody(R"(fn f() {
		int n {
			.constraint = 0..bounds
				.high
			.other = source -> pkg.Amount
			.constraint = (3)
		} = 1;
	})");
			const auto &options    = dynamic_cast<const BindingDeclaration &>(*statements.at(0)).options;
			ASSERT_EQ(options.size(), 3u);
			EXPECT_EQ(options[0].name.getLexeme(), "constraint");
			const auto &range = dynamic_cast<const BinaryExpression &>(*options[0].value);
			EXPECT_EQ(dynamic_cast<const FieldAccessExpression &>(*range.right).name.getLexeme(), "high");
			EXPECT_EQ(options[1].name.getLexeme(), "other");
			EXPECT_EQ(dynamic_cast<const CastExpression &>(*options[1].value).target.getName().getLexeme(), "pkg.Amount");
			EXPECT_EQ(options[2].name.getLexeme(), "constraint");
			EXPECT_EQ(dynamic_cast<const IntegerLiteral &>(*options[2].value).token.getLexeme(), "3");
			EXPECT_GT(options[2].span.endCol, options[2].value->getSpan().endCol);
		}

		TEST (ParserBindingOptions, KeepsNestedFieldAssignmentsInsideTheOptionValue) {
			const auto  statements = parseBody(R"(fn f() {
		int n {
			.first = if (ok) { obj
				.field = 7; obj.field; } else { 0; }
			.next = 2
		} = 0;
	})");
			const auto &options    = dynamic_cast<const BindingDeclaration &>(*statements.at(0)).options;
			ASSERT_EQ(options.size(), 2u);
			const auto &branch = dynamic_cast<const IfExpression &>(*options[0].value).branches.at(0);
			EXPECT_NE(dynamic_cast<const FieldWriteStatement *>(branch.statements.at(0).get()), nullptr);
			EXPECT_EQ(options[1].name.getLexeme(), "next");
		}

		TEST (ParserBindingOptions, DisambiguatesGenericBindingsAndPreservesBraceInitializers) {
			const auto statements = parseBody("fn f() { Box<Item> box { .optName = 1 } := {1, 2}; a < b > c; int later = { return 7; }; }");
			ASSERT_EQ(statements.size(), 3u);
			const auto &box = dynamic_cast<const BindingDeclaration &>(*statements[0]);
			ASSERT_EQ(box.options.size(), 1u);
			EXPECT_EQ(dynamic_cast<const StructLiteral &>(*box.initializer).fields.size(), 2u);
			const auto &comparison = dynamic_cast<const ExpressionStatement &>(*statements[1]);
			EXPECT_EQ(dynamic_cast<const BinaryExpression &>(*comparison.expression).op.getOperator(), OGreater);
			const auto &later = dynamic_cast<const BindingDeclaration &>(*statements[2]);
			EXPECT_TRUE(later.options.empty());
			EXPECT_NE(dynamic_cast<const FunctionBlockExpression *>(later.initializer.get()), nullptr);
		}

		TEST (ParserBindingOptions, DiagnosesMissingDotAndMissingName) {
			try {
				parseBody("fn f() {\n  int n { constraint = 0..4 } = 2;\n}");
				FAIL() << "Expected a missing-dot diagnostic";
			} catch (const cde::SyntaxException &error) {
				EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedToken);
				EXPECT_EQ(error.getSourceLabels().at(0).span.toString(), "2:11-2:11");
				ASSERT_TRUE(error.getGuidance());
				EXPECT_NE(error.getGuidance()->find(".constraint"), std::string::npos);
			}
			try {
				parseBody("fn f() {\n  int n { . = 0..4 } = 2;\n}");
				FAIL() << "Expected a missing option name";
			} catch (const cde::SyntaxException &error) {
				EXPECT_EQ(error.getCode(), cde::DiagnosticCode::ExpectedToken);
				EXPECT_EQ(error.getSourceLabels().at(0).span.toString(), "2:13-2:14");
				EXPECT_NE(error.getMessage().find("binding option name"), std::string::npos);
			}
		}

		TEST (ParserBindingOptions, RequiresAValueAndANewlineBetweenEntries) {
			for (const char *declaration :
			     { "int x {} = 0;", "int x { .key 1 } = 0;", "int x { .key = } = 0;", "int x { .a = 1 .b = 2 } = 0;", "int x { .a = 1, .b = 2 } = 0;",
			       "int x { .a = 1; .b = 2 } = 0;", "int x, y { .a = 1 } = 0;", "int _ { .a = 1 } = 0;", "int x { .a = 1 } = 0" }) {
				SCOPED_TRACE(declaration);
				EXPECT_THROW(parseBody(std::string("fn f() { ") + declaration + " }"), cde::SyntaxException);
			}
		}

	}
}
