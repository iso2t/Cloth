// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstddef>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <variant>

#include <ast/decl/declarations.hpp>
#include <ast/stmt/statements.hpp>
#include <cde/cloth_diagnostic.hpp>
#include <cde/diagnostic_code.hpp>
#include <lexer/lexer.hpp>
#include <parser/parser.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

#include "checked_program_test.hpp"

namespace cloth::test {
	namespace {
		using Code = cde::DiagnosticCode;

		const BlockBody &bodyOf (const CheckedProgram &program, const char *function) {
			const Symbol &symbol    = program.units.front()->getGlobals().at(function).front();
			const auto   &signature = *std::get<const CallableSignature *>(symbol.declaration);
			return std::get<BlockBody>(signature.executableBody()->value);
		}

		const BindingDeclaration &bindingAt (const CheckedProgram &program, const char *function, std::size_t index = 0) {
			return dynamic_cast<const BindingDeclaration &>(*bodyOf(program, function).statements.at(index));
		}

		void expectViolation (const std::string &source, const char *write, const char *option) {
			SCOPED_TRACE(source);
			try {
				checkSource(source);
				FAIL() << "Expected a binding constraint violation";
			} catch (const cde::ClothDiagnostic &error) {
				ASSERT_EQ(error.getCode(), Code::BindingConstraintViolation) << error.what();
				const auto &labels = error.getSourceLabels();
				ASSERT_EQ(labels.size(), 2u);
				EXPECT_EQ(labels[0].span.toString(), write);
				EXPECT_EQ(labels[1].span.toString(), option);
				EXPECT_NE(labels[0].span.source, nullptr);
				EXPECT_EQ(labels[0].span.source, labels[1].span.source);
			}
		}

		TEST (SemanticBindingConstraints, LabelsTheFailingValueAndItsConstraint) {
			expectViolation("fn f() {\n int n { .constraint = 0..4 } = 4;\n}", "2:33-2:34", "2:10-2:28");
			expectViolation("fn f() {\n int n { .constraint = 0..4 } := 4;\n}", "2:34-2:35", "2:10-2:28");
			expectViolation("fn f(int input) {\n int retries { .constraint = 0..4 } = input;\n retries = 4;\n}", "3:12-3:13", "2:16-2:34");
			const std::string two = "fn f() {\n int wide { .constraint = 0..8 } = 1;\n int narrow { .constraint = 0..4 } = 1;\n";
			expectViolation(two + " wide, narrow = 3, 4;\n}", "4:20-4:21", "3:15-3:33");
			expectViolation(two + " wide, narrow = 4;\n}", "4:17-4:18", "3:15-3:33");
			const std::string update = "fn f() {\n int n { .constraint = 0..4 } = 3;\n";
			expectViolation(update + " n += 1;\n}", "3:2-3:8", "2:10-2:28");
			expectViolation(update + " n++;\n}", "3:2-3:5", "2:10-2:28");
		}

		TEST (SemanticBindingConstraints, ChecksTheStoredNumericValueAtItsDeclaredPrecision) {
			const CheckedProgram valid = checkSource(R"(fn f() {
    unsigned int<4> n { .constraint = 0..=1 } = 1;
    n += 15;
    n++;
    n--;
    int<8> signedValue { .constraint = -128..=0 } := 127 + 1;
    int<8> converted { .constraint = 1..=1 } := 257 -> int<8>;
    float<16> half { .constraint = 1.0..=1.0 } = 1.0001;
    half += 0.0001;
    float real { .constraint = -0.0..=0.0 } := 0.0;
})");
			EXPECT_TRUE(valid.constraintChecks.empty());
			for (const char *source :
			     { "fn f() { unsigned int<4> n { .constraint = 0..=1 } = 0; n--; }", "fn f() { int<8> n { .constraint = 0..=127 } = 127; n++; }",
			       "fn f() { int n { .constraint = -2..=2 } = 0; n = -3; }",
			       "fn f() { int<96> n { .constraint = 18446744073709551616..=18446744073709551617 } = 18446744073709551617; n++; }",
			       "fn f() { float<16> n { .constraint = 0.0..1.0 } = 0.9999; }", "fn f() { float n { .constraint = 0.0..=1.0 } = 0.0 / 0.0; }",
			       "fn f() { float n { .constraint = 0.0..=1.0 } = 1.0 / 0.0; }" })
				expectError(source, Code::BindingConstraintViolation);
		}

		TEST (SemanticBindingConstraints, RecordsRuntimeChecksPerDestinationAndResultSlot) {
			const CheckedProgram program = checkSource(R"(fn<int, int> pair(int n) = n, n;
fn write(int input) {
    int a { .constraint = 0..4 } = input;
    int b { .constraint = 0..=8 } = 2;
    int plain = 0;
    a, plain, b = input;
    a, _, b = 1, input, input;
    a, b = pair(input);
    a += 4;
    b--;
    b = 2;
    b++;
    a = input;
    int fixed { .constraint = 1..=3 } := input;
})");
			const Token         &a = bindingAt(program, "write").name, &b = bindingAt(program, "write", 1).name;
			const auto          &statements = bodyOf(program, "write").statements;
			const auto          &broadcast  = dynamic_cast<const MultiAssignmentStatement &>(*statements.at(3));
			const auto          &list       = dynamic_cast<const MultiAssignmentStatement &>(*statements.at(4));
			const auto          &call       = dynamic_cast<const MultiAssignmentStatement &>(*statements.at(5));
			const Token         &fixed      = bindingAt(program, "write", 11).name;
			const auto          &checks     = program.constraintChecks;
			ASSERT_EQ(checks.size(), 10u);
			EXPECT_EQ(checks.at(&a), &a);
			EXPECT_EQ(checks.at(&broadcast.targets[0].getToken()), &a);
			EXPECT_EQ(checks.at(&broadcast.targets[2].getToken()), &b);
			EXPECT_EQ(checks.at(&list.targets[2].getToken()), &b);
			EXPECT_EQ(checks.at(&call.targets[0].getToken()), &a);
			EXPECT_EQ(checks.at(&call.targets[1].getToken()), &b);
			EXPECT_EQ(checks.at(&dynamic_cast<const AssignmentStatement &>(*statements.at(6)).name), &a);
			EXPECT_EQ(checks.at(&dynamic_cast<const UpdateStatement &>(*statements.at(7)).name), &b);
			EXPECT_EQ(checks.at(&dynamic_cast<const AssignmentStatement &>(*statements.at(10)).name), &a);
			EXPECT_EQ(checks.at(&fixed), &fixed);
		}

		TEST (SemanticBindingConstraints, MergesStoredValuesAndInvalidatesDeferredAndRepeatedWrites) {
			const CheckedProgram program = checkSource(R"(fn f(bool flag) {
    int n { .constraint = 0..=2 } = 2;
    if (flag) n = 1;
    n++;
    n = 2;
    while (flag) { n--; }
    int later = { n++; return 0; };
    n = 2;
    int result = later;
    n++;
})");
			ASSERT_EQ(program.constraintChecks.size(), 4u);
			const Token &n = bindingAt(program, "f").name;
			for (const auto &[write, declaration] : program.constraintChecks) {
				EXPECT_EQ(write->getNameKey(), "n");
				EXPECT_EQ(declaration, &n);
			}
			expectError("fn f(bool flag) { int n { .constraint = 0..=2 } = 0; if (flag) n = 2; else n = 2; n++; }", Code::BindingConstraintViolation);
			EXPECT_TRUE(checkSource(R"(fn f() {
    int n { .constraint = 0..=2 } = 2;
    if (true) { int n { .constraint = 8..=12 } = 9; n++; }
    n--;
    int other { .constraint = 0..=2 } = 2;
    n, other = other, n;
    other++;
})")
			                .constraintChecks.empty());
			EXPECT_TRUE(checkSource("using std::system; fn f() { int n { .constraint = 0..=2 } = 1; n = std::exit(0); }", {}, STANDARD_LIBRARY)
			                .constraintChecks.empty());
			const CheckedProgram zeros = checkSource(R"(fn f(bool flag) {
    float z { .constraint = -1.0..=1.0 } = 0.0;
    float ordinary = z;
    if (flag) z = -0.0;
    float copy { .constraint = -1.0..=1.0 } = z;
})");
			EXPECT_TRUE(std::holds_alternative<std::monostate>(zeros.expressions.at(bindingAt(zeros, "f", 1).initializer.get()).numericConstant));
			EXPECT_TRUE(std::holds_alternative<std::monostate>(zeros.expressions.at(bindingAt(zeros, "f", 3).initializer.get()).numericConstant));
		}

		TEST (SemanticBindingConstraints, KeepsTypeMutabilityAndArithmeticDiagnostics) {
			expectError("fn f() { int n { .constraint = 0..4 } := 1; n = 4; }", Code::ImmutableBinding);
			expectError("fn f() { int n { .constraint = 0..4 } = 1; n = false; }", Code::TypeMismatch);
			expectError("fn f() { int n { .constraint = 0..4 } = 1; int other = 0; n, other = 4, false; }", Code::TypeMismatch);
			expectError("fn f() { int<8> n { .constraint = 0..4 } = 128; }", Code::IntegerRange);
			expectError("fn f() { int n { .constraint = 0..4 } = 1; n /= 0; }", Code::IntegerZeroDivisor);
		}

		TEST (SemanticBindingConstraints, FoldsBoundsAndKeepsConstraintsOnTheirOwnBindings) {
			const CheckedProgram      program = checkSource(R"(fn<int<8>> copy(int<8> input) {
    int<8> n { .constraint = (-3 * 2)..(2 + 3) } = input;
    if (true) { int<8> n { .constraint = 7..=7 } := 7; }
    int<8> plain = n;
    int<8> own { .constraint = -10..=10 } = n;
    return plain;
})");
			const BindingDeclaration &outer = bindingAt(program, "copy"), &plain = bindingAt(program, "copy", 2), &own = bindingAt(program, "copy", 3);
			ASSERT_EQ(program.bindingConstraints.size(), 3u);
			const BindingConstraint &constraint = program.bindingConstraints.at(&outer.name);
			EXPECT_EQ(std::get<IntegerConstant>(constraint.lower), (IntegerConstant{ .magnitude = { 6 }, .negative = true }));
			EXPECT_EQ(std::get<IntegerConstant>(constraint.upper), (IntegerConstant{ .magnitude = { 5 } }));
			EXPECT_FALSE(constraint.upperInclusive);
			EXPECT_EQ(constraint.span.toString(), outer.options.front().span.toString());
			EXPECT_FALSE(program.bindingConstraints.contains(&plain.name));
			EXPECT_EQ(program.localTypes.at(&outer.name), program.localTypes.at(&plain.name));
			EXPECT_EQ(program.expressions.at(plain.initializer.get()).binding, &outer.name);
			EXPECT_EQ(program.expressions.at(own.initializer.get()).binding, &outer.name);
			EXPECT_EQ(std::get<IntegerConstant>(program.bindingConstraints.at(&own.name).upper), (IntegerConstant{ .magnitude = { 10 } }));
			for (const auto &[token, bounds] : program.bindingConstraints) {
				if (token == &outer.name || token == &own.name) continue;
				EXPECT_EQ(token->getNameKey(), "n");
				EXPECT_EQ(std::get<IntegerConstant>(bounds.lower), (IntegerConstant{ .magnitude = { 7 } }));
				EXPECT_EQ(bounds.upper, bounds.lower);
				EXPECT_TRUE(bounds.upperInclusive);
			}
		}

		TEST (SemanticBindingConstraints, LabelsUnknownAndRepeatedDottedNames) {
			try {
				checkSource("fn f() { int n {\n .other = 0..4\n} = 0; }");
				FAIL() << "Expected an unknown binding option";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::UnknownBindingOption);
				EXPECT_EQ(error.getSourceLabels().at(0).span.toString(), "2:2-2:8");
			}
			try {
				checkSource("fn f() { int n {\n .constraint = 0..4\n .constraint = 1..5\n} = 2; }");
				FAIL() << "Expected a repeated binding option";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::DuplicateBindingOption);
				ASSERT_EQ(error.getSourceLabels().size(), 2u);
				EXPECT_EQ(error.getSourceLabels()[0].span.toString(), "3:2-3:13");
				EXPECT_EQ(error.getSourceLabels()[1].span.toString(), "2:2-2:13");
			}
		}

		TEST (SemanticBindingConstraints, RequiresAnExplicitEagerNumericLocal) {
			for (const char *source : { "fn f() { def n { .constraint = 0..4 } = 1; }", "fn f() { int n { .constraint = 0..4 } = { return 1; }; }",
			                            "fn f() { int? n { .constraint = 0..4 } = 1; }", "fn f() { int[] n { .constraint = 0..4 } = [1]; }",
			                            "fn f() { bool n { .constraint = 0..4 } = true; }", "fn f<T>(T input) { T n { .constraint = 0..4 } = input; }" })
				expectError(source, Code::InvalidBindingConstraint);
			for (const char *source : { "fn f() { int n, m { .constraint = 0..4 } = 1; }", "typedef<class> Box { pub def<int> n { .constraint = 0..4 } = 1; }",
			                            "fn f(int n { .constraint = 0..4 }) {}", "fn f(int[] items) { for (int n { .constraint = 0..4 } <- items) {} }" })
				expectError(source, Code::ExpectedToken);
		}

		TEST (SemanticBindingConstraints, AcceptsNamedRangesAndTheirFieldsAtTheDeclaredWidth) {
			const std::string source = "const Range<int> R = 1..3;\n";
			EXPECT_NO_THROW(checkSource(source + R"(
fn f(int input) {
    int a { .constraint = R } = input;
    int b { .constraint = R.start..=R.end } = 3;
}
)",
			                            {}, STANDARD_LIBRARY));
			expectError(source + "fn f() { int n { .constraint = R } = 3; }", Code::BindingConstraintViolation, STANDARD_LIBRARY);
			expectError(source + "fn f() { int<8> n { .constraint = R } = 2; }", Code::InvalidBindingConstraint, STANDARD_LIBRARY);
			expectError(source + "fn f(Range<int> R) { int n { .constraint = R } = 2; }", Code::InvalidBindingConstraint, STANDARD_LIBRARY);
			expectError("const Range<int> R = 1..1; fn f() { int n { .constraint = R } = 1; }", Code::InvalidBindingConstraint, STANDARD_LIBRARY);
		}

		TEST (SemanticBindingConstraints, RejectsRuntimeEndpointsAndRequiresANonemptyRange) {
			for (const char *range : { "span", "1", "limit..4", "0..(limit + 1)", "0..source()", "0..source()::max", "4..1", "4..=1", "4..4" })
				expectError(std::string("fn<int> source() = 4;\nfn f(int limit, Range<int> span) { int n { .constraint = ") + range + " } = 1; }",
				            Code::InvalidBindingConstraint, STANDARD_LIBRARY);
			expectError("fn f() { int n { .constraint = 0..n } = 1; }", Code::UnknownName);
			expectError("typedef<class> Source { pub operator ::reading() -> int = 2; }\n"
			            "fn f(Source input) { int n { .constraint = 0..input::reading::max } = 1; }",
			            Code::InvalidBindingConstraint);
			EXPECT_NO_THROW(checkSource("fn f(bool again) { while (again) { int n { .constraint = (1 + 1)..4 } := 2; } }"));
		}

		TEST (SemanticBindingConstraints, UsesIntegerSignednessAndTheTargetWidth) {
			expectError("fn f() { int<8> n { .constraint = -129..0 } = 0; }", Code::IntegerRange);
			expectError("fn f() { int<8> n { .constraint = 0..128 } = 0; }", Code::IntegerRange);
			expectError("fn f() { unsigned int<8> n { .constraint = -1..1 } = 0; }", Code::IntegerRange);
			expectError("fn f() { unsigned int<8> n { .constraint = 0..=256 } = 0; }", Code::IntegerRange);
			expectError("fn f() { int<12> n { .constraint = 0..=3000 } = 2; }", Code::IntegerRange);
			EXPECT_NO_THROW(checkSource("fn f() { unsigned int<12> n { .constraint = 0..=3000 } = 2; }"));
			EXPECT_NO_THROW(checkSource("fn f() { int<8> n { .constraint = -128..=127 } = 0; unsigned int<8> u { .constraint = 0..=255 } = 2; }"));
			const CheckedProgram wide =
			    checkSource("fn f() { int<96> n { .constraint = 18446744073709551616..18446744073709551617 } = 18446744073709551616; }");
			const BindingConstraint &bounds = wide.bindingConstraints.at(&bindingAt(wide, "f").name);
			EXPECT_EQ(std::get<IntegerConstant>(bounds.lower), (IntegerConstant{ .magnitude = { 0, 0, 1 } }));
			EXPECT_EQ(std::get<IntegerConstant>(bounds.upper), (IntegerConstant{ .magnitude = { 1, 0, 1 } }));
			for (const std::string source :
			     { "fn f() { usize n { .constraint = 0..4294967296 } = 2; }", "fn f() { isize n { .constraint = -2147483649..0 } = -1; }" }) {
				EXPECT_NO_THROW(checkSource(source, { .sizeBits = 64 }));
				try {
					checkSource(source, { .sizeBits = 32 });
					FAIL() << "Expected a 32-bit endpoint overflow";
				} catch (const cde::ClothDiagnostic &error) {
					EXPECT_EQ(error.getCode(), Code::IntegerRange);
				}
			}
		}

		TEST (SemanticBindingConstraints, ComparesFiniteBoundsAfterFloatingPointRounding) {
			expectError("fn f() { float<16> n { .constraint = 1.0..1.0001 } = 1.0; }", Code::InvalidBindingConstraint);
			expectError("fn f() { float<16> n { .constraint = 0.0..(256.0 * 256.0) } = 1.0; }", Code::InvalidBindingConstraint);
			expectError("fn f() { float<16> n { .constraint = 0.0..65520.0 } = 1.0; }", Code::FloatRange);
			expectError("fn f() { float<32> n { .constraint = 16777216.0..16777217.0 } = 16777216.0; }", Code::InvalidBindingConstraint);
			expectError("fn f() { float n { .constraint = -0.0..0.0 } = 0.0; }", Code::InvalidBindingConstraint);
			EXPECT_NO_THROW(checkSource("fn f() { float n { .constraint = -0.0..=0.0 } = 0.0; }"));
			const CheckedProgram     program = checkSource(R"(fn f() {
    float<16> half { .constraint = 1.0..=1.0001 } := 1.0;
    float<32> single { .constraint = -1.0..(1.0 + 0.25) } = 0.0;
    float<64> real { .constraint = 1.0..1.0001 } = 1.0;
})");
			const BindingConstraint &half    = program.bindingConstraints.at(&bindingAt(program, "f").name);
			EXPECT_EQ(std::get<double>(half.lower), 1.0);
			EXPECT_EQ(half.upper, half.lower);
			EXPECT_TRUE(half.upperInclusive);
			EXPECT_EQ(std::get<double>(program.bindingConstraints.at(&bindingAt(program, "f", 1).name).upper), 1.25);
			EXPECT_EQ(std::get<double>(program.bindingConstraints.at(&bindingAt(program, "f", 2).name).upper), 1.0001);
		}

		TEST (SemanticBindingConstraints, FoldsFloatingPowersInConstraintEndpoints) {
			const CheckedProgram     program = checkSource(R"(const float<16> ROOT = 2.0 ** 0.5;
fn f() {
    float<16> half { .constraint = (2.0 ** 0.5)..=ROOT } := 1.4140625;
    float single { .constraint = 0.0..=(2.0 ** 3.0) } = 8.0;
    float<64> real { .constraint = -(2.0 ** 2.0)..(1.0 + 2.0 ** 3.0) } = 8.0;
})");
			const BindingConstraint &half    = program.bindingConstraints.at(&bindingAt(program, "f").name);
			EXPECT_EQ(std::get<double>(half.lower), 1.4140625);
			EXPECT_EQ(half.lower, half.upper);
			EXPECT_EQ(std::get<double>(program.bindingConstraints.at(&bindingAt(program, "f", 1).name).upper), 8.0);
			const BindingConstraint &real = program.bindingConstraints.at(&bindingAt(program, "f", 2).name);
			EXPECT_EQ(std::get<double>(real.lower), -4.0);
			EXPECT_EQ(std::get<double>(real.upper), 9.0);
			EXPECT_TRUE(program.constraintChecks.empty());
			expectError("fn f(float power) { float n { .constraint = 0.0..=(2.0 ** power) } = 1.0; }", Code::InvalidBindingConstraint);
			expectError("fn f() { float n { .constraint = 0.0..(2.0 ** 3.0) } = 8.0; }", Code::BindingConstraintViolation);
		}

		TEST (SemanticBindingConstraints, ChecksEachConcreteGenericWidth) {
			const std::filesystem::path library = std::filesystem::path(__FILE__).parent_path() / "../../../../Stdlib/StandardLibrary/src";
			const std::string           generic = R"(fn<T> bounded<T: Number>(T input) {
    T value { .constraint = T::min..=T::max } = input;
    return value;
}
)";
			Lexer                       lexer(generic + "fn<int<8>> small(int<8> n) = bounded(n);\nfn<int<16>> large(int<16> n) = bounded(n);");
			const CheckedProgram        program(SymbolTable(Parser(lexer).parse()), {}, library);
			const BindingDeclaration   &value = bindingAt(program, "bounded");
			EXPECT_FALSE(program.bindingConstraints.contains(&value.name));
			EXPECT_FALSE(program.constraintChecks.contains(&value.name));
			for (const auto &[name, width] : { std::pair{ "small", 8u }, std::pair{ "large", 16u } }) {
				const Symbol          &caller   = program.units.front()->getGlobals().at(name).front();
				const GenericInstance *instance = program.expressions.at(&bodyExpression(caller)).instance;
				ASSERT_NE(instance, nullptr);
				EXPECT_EQ(instance->body.localTypes.at(&value.name).width, width);
				EXPECT_EQ(instance->body.constraintChecks.at(&value.name), &value.name);
				const BindingConstraint &bounds = instance->body.bindingConstraints.at(&value.name);
				const unsigned           limit  = 1u << (width - 1);
				EXPECT_EQ(std::get<IntegerConstant>(bounds.lower), (IntegerConstant{ .magnitude = { limit }, .negative = true }));
				EXPECT_EQ(std::get<IntegerConstant>(bounds.upper), (IntegerConstant{ .magnitude = { limit - 1 } }));
			}
			for (const std::string &source : { generic + "typedef<class> Amount : Number {}\nfn use(Amount n) { bounded(n); }",
			                                   std::string("fn unused<T: Number>(T input) { T value { .constraint = input..=input } = input; }") }) {
				try {
					CheckedProgram const invalid(SymbolTable(Parser(Lexer(source)).parse()), {}, library);
					FAIL() << "Expected an invalid binding constraint";
				} catch (const cde::ClothDiagnostic &error) {
					EXPECT_EQ(error.getCode(), Code::InvalidBindingConstraint);
				}
			}
		}
	}
}
