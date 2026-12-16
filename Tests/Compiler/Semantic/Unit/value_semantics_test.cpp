// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <ast/decl/enum_declaration.hpp>
#include <ast/stmt/for_statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_reference.hpp>
#include <semantic/resolved_type.hpp>

#include "ast/decl/declarations.hpp"
#include "ast/expr/expression.hpp"
#include "ast/expr/expressions.hpp"
#include "cde/cloth_diagnostic.hpp"
#include "cde/diagnostic_code.hpp"
#include "checked_program_test.hpp"
#include "file/source_file.hpp"
#include "gtest/gtest.h"
#include "lexer/lexer.hpp"
#include "semantic/checked_program.hpp"
#include "semantic/symbol_table.hpp"
#include "token/token.hpp"

namespace cloth::test {
	namespace {
		using Code = cde::DiagnosticCode;

		const Expression &returnedExpression (const CheckedProgram &program, std::string_view name) {
			return bodyExpression(program.units.front()->getGlobals().at(std::string(name)).front());
		}

		const ExpressionInfo &returned (const CheckedProgram &program, std::string_view name = "value") {
			return program.expressions.at(&returnedExpression(program, name));
		}

		const ForStatement &firstLoop (const CheckedProgram &program, std::string_view name) {
			const Symbol &function = program.units.front()->getGlobals().at(std::string(name)).front();
			const auto &signature = *std::get<const CallableSignature *>(function.declaration);
			return dynamic_cast<const ForStatement &>(*std::get<BlockBody>(signature.executableBody()->value).statements.at(0));
		}

		TEST (SemanticValues, NormalizesIntegerBooleanValuesOnBothTargets) {
			for (unsigned const u_bits : { 32u, 64u }) {
				SCOPED_TRACE(u_bits);
				const CheckedProgram cp_program = checkSource(R"(fn<bool> zero() = 0 == false;
fn<bool> falseOne() = false == 1;
fn<bool> nonzero() = true == 2;
fn<bool> negative() = -2 == true;
fn<bool> different() = false != isize::min;
fn<bool> same() = usize::max != true;
fn<bool> highWord() = int<96>::min -> bool;
fn<bool> castZero() = (2 - 2) -> bool;
fn<bool> castAndCompare() = (-5 -> bool) == true;
fn<bool> wrapped() = ((255 -> unsigned int<8>) + 1) == false;
fn<bool> dynamic(bool flag, int n) = n == flag;
fn<bool> lifted(bool? flag, int? n) = flag != n;
fn<bool?> nullable(int? n) = n;
fn<bool> defaulted(bool value ?: -3) = value;
fn<bool> inputs(int n, unsigned int<12> u, isize s, usize z) {
    bool x = 0;
    x = n;
    bool[3] a = [u, s, z];
    a[1] = n;
    return x;
}
fn<int> branch() { if (true == -9) return 7; }
fn<int> skipped() { if (false == 1) {} else return 7; }
fn<int> loop() { do { return 7; } while (false == 1); }
)",
				                                              { .sizeBits = u_bits });
				for (const char *s_name : { "zero", "nonzero", "negative", "different", "highWord", "castAndCompare", "wrapped" }) {
					SCOPED_TRACE(s_name);
					EXPECT_EQ(returned(cp_program, s_name).numericConstant, NumericConstant(IntegerConstant{ { 1 } }));
				}
				for (const char *s_name : { "falseOne", "same", "castZero" }) {
					SCOPED_TRACE(s_name);
					EXPECT_EQ(returned(cp_program, s_name).numericConstant, NumericConstant(IntegerConstant{ { 0 } }));
				}
				for (const char *s_name : { "dynamic", "lifted" }) {
					EXPECT_TRUE(returned(cp_program, s_name).booleanEquality);
					EXPECT_FALSE(returned(cp_program, s_name).integerTruth().has_value());
				}
				const SymbolScope  &ss_globals  = cp_program.units.front()->getGlobals();
				const ResolvedType &rt_nullable = cp_program.declarations.at(&ss_globals.at("nullable").front()).returns.front();
				EXPECT_TRUE(rt_nullable.convertsIntegerToBool(returned(cp_program, "nullable").types.front()));
				const CallableSignature &cs_inputs = *std::get<const CallableSignature *>(ss_globals.at("inputs").front().declaration);
				const auto &bd_binding = dynamic_cast<const BindingDeclaration &>(*std::get<BlockBody>(cs_inputs.executableBody()->value).statements.front());
				const ExpressionInfo &ei_initializer = cp_program.expressions.at(bd_binding.initializer.get());
				EXPECT_EQ(cp_program.localTypes.at(&bd_binding.name), ResolvedType(KBoolean));
				EXPECT_EQ(ei_initializer.types.front(), ResolvedType(KInteger));
				EXPECT_EQ(ei_initializer.integerTruth(), false);
			}
			expectError("fn<bool> f(float x) = x;", Code::ReturnType);
			expectError("fn<bool> f(int? x) = x;", Code::ReturnType);
			expectError("fn<bool> f(float x) = false == x;", Code::IncomparableTypes);
			expectError("fn<bool> f(int x) = false === x;", Code::IncomparableTypes);
			expectError("fn<bool> f(int[] x, bool[] flags) = x == flags;", Code::IncomparableTypes);
			expectError("fn<bool> f(int n) = !n;", Code::UnaryOperand);
			expectError("fn<int> f() { if (false == 1) return 1; }", Code::MissingReturn);
		}

		TEST (SemanticValues, PrefersIntegerOverloadsBeforeBooleanConversion) {
			const CheckedProgram cp_program = checkSource(R"(fn<int> pick(int n) = n;
fn<bool> pick(bool b) = b;
fn<int<8>> narrow(int<8> n) = n;
fn<bool> narrow(bool b) = b;
fn<bool> accept(bool b) = b;
fn<bool> choose(bool b) = b;
fn<T> choose<T>(T n) = n;
fn<int> integer() = pick(0);
fn<bool> boolean() = pick(false);
fn<int<8>> contextual() = narrow(1);
fn<int> inferred() = choose(1);
fn<bool> converted(int n) = accept(n);
fn<int> arrayPick(int<8>[] values) = 1;
fn<bool> arrayPick(bool[] flags) = true;
fn<int> arrayLiteral() = arrayPick([1, 2]);
typedef<struct> Flag {
    pub operator ==(bool b) = b;
    pub operator ==(int<8> n) = false;
}
fn<bool> operatorLiteral(Flag f) = f == 2;
fn<bool> operatorFlag(Flag f) = f == true;
fn<bool> operatorConverted(Flag f, usize n) = f == n;
)");
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			EXPECT_EQ(returned(cp_program, "integer").argumentContract, &ss_globals.at("pick")[0]);
			EXPECT_EQ(returned(cp_program, "boolean").argumentContract, &ss_globals.at("pick")[1]);
			EXPECT_EQ(returned(cp_program, "contextual").argumentContract, &ss_globals.at("narrow")[0]);
			EXPECT_EQ(returned(cp_program, "inferred").argumentContract, &ss_globals.at("choose")[1]);
			EXPECT_EQ(returned(cp_program, "converted").argumentContract, &ss_globals.at("accept")[0]);
			EXPECT_EQ(returned(cp_program, "arrayLiteral").argumentContract, &ss_globals.at("arrayPick")[0]);
			const ExpressionInfo &ei_flag = returned(cp_program, "operatorFlag");
			ASSERT_NE(ei_flag.argumentContract, nullptr);
			EXPECT_NE(returned(cp_program, "operatorLiteral").argumentContract, ei_flag.argumentContract);
			EXPECT_EQ(returned(cp_program, "operatorConverted").argumentContract, ei_flag.argumentContract);
			EXPECT_FALSE(returned(cp_program, "operatorConverted").booleanEquality);
			expectError("typedef<struct> F { pub operator ==(bool b) = b;\n operator ==(int n) = true; }\nfn<bool> check(F f) = f == 1;",
			            Code::PrivateClassMember);
		}

		TEST (SemanticValues, TargetWidthsApplyToLiteralsCastsAndExtents) {
			for (unsigned const bits : { 32u, 64u }) {
				const CheckedProgram program = checkSource("fn<usize> value() = usize::max;\nfn<isize> low() = isize::min;", { .sizeBits = bits });
				EXPECT_EQ(std::get<IntegerConstant>(returned(program).numericConstant).magnitude, IntegerValue(bits / 32, UINT32_MAX));
				EXPECT_TRUE(std::get<IntegerConstant>(returned(program, "low").numericConstant).negative);
			}
			for (const std::string source : { "fn<usize> value() = 4294967296;", "fn<isize> value() = -2147483649;", "fn read(int[4294967296] data) {}" }) {
				SCOPED_TRACE(source);
				EXPECT_NO_THROW(checkSource(source, { 64 }));
				try {
					checkSource(source, { .sizeBits = 32 });
					FAIL();
				} catch (const cde::ClothDiagnostic &error) {
					EXPECT_EQ(error.getCode(), source.starts_with("fn read") ? Code::InvalidArray : Code::IntegerRange);
				}
			}
		}

		TEST (SemanticValues, ComplementsIntegerConstantsAtTheOperandWidth) {
			for (const unsigned u_bits : { 32u, 64u }) {
				SCOPED_TRACE(u_bits);
				const CheckedProgram cp_program = checkSource(R"(fn<int> value() = ~-43;
fn<int> product() = ~2 * 3;
fn<int<8>> minimum() = ~127;
fn<int<8>> maximum() = ~-128;
fn<unsigned int<12>> narrow() = ~0;
fn<unsigned int<65>> wide() = ~1;
fn<usize> sized() = ~0;
fn<int> computedDivisor() = 1 / ~-1;
)",
				                                              { .sizeBits = u_bits });
				EXPECT_EQ(returned(cp_program).numericConstant, NumericConstant(IntegerConstant{ { 42 } }));
				EXPECT_EQ(returned(cp_program, "product").numericConstant, NumericConstant(IntegerConstant{ { 9 }, true }));
				EXPECT_EQ(returned(cp_program, "minimum").numericConstant, NumericConstant(IntegerConstant{ { 128 }, true }));
				EXPECT_EQ(returned(cp_program, "maximum").numericConstant, NumericConstant(IntegerConstant{ { 127 } }));
				EXPECT_EQ(returned(cp_program, "narrow").numericConstant, NumericConstant(IntegerConstant{ { 4095 } }));
				EXPECT_EQ(returned(cp_program, "wide").numericConstant, NumericConstant(IntegerConstant{ { UINT32_MAX - 1, UINT32_MAX, 1 } }));
				EXPECT_EQ(returned(cp_program, "sized").numericConstant, NumericConstant(IntegerConstant{ IntegerValue(u_bits / 32, UINT32_MAX) }));
				EXPECT_TRUE(std::holds_alternative<std::monostate>(returned(cp_program, "computedDivisor").numericConstant));
			}
			expectError("fn<float> f(float x) = ~x;", Code::UnaryOperand);
			expectError("fn<bool> f(bool x) = ~x;", Code::UnaryOperand);
			expectError("fn<int> f() = ~2147483648;", Code::IntegerRange);
			expectError("typedef<class> C { operator ~(int x) = x; }", Code::InvalidOperatorDeclaration);
		}

		TEST (SemanticValues, BitwiseAndUsesMatchingIntegerTypesAndFoldsAtTheirWidth) {
			for (const unsigned bits : { 32u, 64u }) {
				const CheckedProgram program = checkSource(R"(fn<int> value() = 46 & 43;
fn<int<8>> negative() = -2 & -7;
fn<unsigned int<8>> narrow() = 255 & 170;
fn<int<65>> wide() = int<65>::min & -1;
fn<unsigned int<97>> zero() = 4294967296 & 8589934592;
fn<usize> sized() = usize::max & ~0;
)",
				                                           { .sizeBits = bits });
				EXPECT_EQ(returned(program).numericConstant, NumericConstant(IntegerConstant{ { 42 } }));
				EXPECT_EQ(returned(program, "negative").numericConstant, NumericConstant(IntegerConstant{ { 8 }, true }));
				EXPECT_EQ(returned(program, "narrow").numericConstant, NumericConstant(IntegerConstant{ { 170 } }));
				EXPECT_EQ(returned(program, "wide").numericConstant, NumericConstant(IntegerConstant{ { 0, 0, 1 }, true }));
				EXPECT_EQ(returned(program, "zero").numericConstant, NumericConstant(IntegerConstant{ { 0 } }));
				EXPECT_EQ(returned(program, "sized").numericConstant, NumericConstant(IntegerConstant{ IntegerValue(bits / 32, UINT32_MAX) }));
			}
			expectError("fn<float> f(float x) = x & 1;", Code::BinaryOperands);
			expectError("fn<bool> f(bool x) = true & x;", Code::BinaryOperands);
			expectError("fn<int> f(int<8> x, unsigned int<8> y) = x & y;", Code::MixedIntegers);
			expectError("fn<int> f(int<8> x, int<16> y) = x & y;", Code::MixedIntegers);
			expectError("fn<int> f(int? x) = x & 1;", Code::NullablePayloadAccess);
		}

		TEST (SemanticValues, FoldsMasksAndCheckedShiftsAtTheLeftWidth) {
			for (const unsigned bits : { 32u, 64u }) {
				SCOPED_TRACE(bits);
				const auto program = checkSource(R"(fn<unsigned int<97>> high() = 1 | (1 << 96);
fn<unsigned int<97>> toggle() = (1 << 96 | 3) ^ 1;
fn<int<12>> negative() = -3 >> 1;
fn<int<12>> flip() = -1 ^ 0xff;
fn<unsigned int<12>> wrap() = 0x801 << 2 + 1;
fn<int<97>> sign() = int<97>::min >> 96;
fn<unsigned int<65536>> top() = unsigned int<65536>::max >> 65535;
fn<usize> sized() = usize::max >> 1;
fn<unsigned int<1>> one() = 1 << 0;
fn<int<8>> pick(int<8> n) = n;
fn<int<16>> pick(int<16> n) = n;
fn<int<16>> chosen() = pick(1 << 8);)",
				                                 { .sizeBits = bits });
				const auto folded  = [&] (const char *name) { return std::get<IntegerConstant>(returned(program, name).numericConstant); };
				EXPECT_EQ(folded("high"), (IntegerConstant{ { 1, 0, 0, 1 } }));
				EXPECT_EQ(folded("toggle"), (IntegerConstant{ { 2, 0, 0, 1 } }));
				EXPECT_EQ(folded("negative"), (IntegerConstant{ { 2 }, true }));
				EXPECT_EQ(folded("flip"), (IntegerConstant{ { 256 }, true }));
				EXPECT_EQ(folded("wrap"), (IntegerConstant{ { 8 } }));
				EXPECT_EQ(folded("sign"), (IntegerConstant{ { 1 }, true }));
				EXPECT_EQ(folded("top"), (IntegerConstant{ { 1 } }));
				EXPECT_EQ(folded("one"), (IntegerConstant{ { 1 } }));
				IntegerValue maximum(bits / 32, UINT32_MAX);
				maximum.back() >>= 1;
				EXPECT_EQ(folded("sized").magnitude, maximum);
				EXPECT_EQ(returned(program, "chosen").argumentContract, &program.units.front()->getGlobals().at("pick")[1]);
			}
		}

		TEST (SemanticValues, DiagnosesInvalidShiftCountsAndBitwiseOperandTypes) {
			expectError("fn<int<12>> f(int<12> x) = x << (5 + 7);", Code::ShiftCountOutOfRange);
			expectError("fn<int<8>> f(int<8> x) = x>>-1;", Code::ShiftCountOutOfRange);
			expectError("fn<int<1>> f(int<1> x) = x << 1;", Code::ShiftCountOutOfRange);
			expectError("fn<int> f(int x) = x >> unsigned int<97>::max;", Code::ShiftCountOutOfRange);
			expectError("fn<int> f(int x, float n) = x >> n;", Code::BinaryOperands);
			expectError("fn<int> f(int x, int? n) = x << n;", Code::NullablePayloadAccess);
			expectError("fn<int> f(int? x, int n) = x << n;", Code::NullablePayloadAccess);
			expectError("fn<int> f(int<8> x, int<16> y) = x ^ y;", Code::MixedIntegers);
			expectError("fn<int> f(int<8> x, unsigned int<8> y) = x | y;", Code::MixedIntegers);
			expectError("fn<bool> f(bool x) = x ^ true;", Code::BinaryOperands);
		}

		TEST (SemanticValues, NumericConstantsPreserveWidthRoundingAndInvalidCasts) {
			const CheckedProgram program = checkSource(R"(fn<int<16>> value() = -1 -> unsigned int<8> -> int<16>;
fn<unsigned int<65>> wide() = -1 -> unsigned int<64> -> float<64> -> unsigned int<65>;
fn<float<16>> midpoint() = 1.00048828125;
fn<float<16>> above() = 1.000488281250000001;
fn<float<64>> negativeZero() = -0.0 -> float<64>;
fn<int<8>> invalid() = 127.99 -> float<16> -> int<8>;
fn<int> dynamic(float input) = input -> int;
fn<int<8>?> nullable() = 127.5 -> float? -> int<8>?;
fn<int<129>> divide() = ((18446744073709551616 + (0 -> int<129>)) * 9) / 3;
fn<unsigned int<128>> quotient() = unsigned int<128>::max / 18446744073709551617;
fn<unsigned int<128>> remainder() = unsigned int<128>::max % 18446744073709551617;
fn<int> infinity() = (1.0 / 0.0) -> int;
fn<int> nan() = (0.0 / 0.0) -> int;
)");
			EXPECT_EQ(std::get<IntegerConstant>(returned(program).numericConstant), (IntegerConstant{ { 255 } }));
			EXPECT_EQ(std::get<IntegerConstant>(returned(program, "wide").numericConstant).magnitude, (IntegerValue{ 0, 0, 1 }));
			EXPECT_EQ(std::get<IntegerConstant>(returned(program, "divide").numericConstant).magnitude, (IntegerValue{ 0, 0, 3 }));
			EXPECT_EQ(std::get<IntegerConstant>(returned(program, "quotient").numericConstant).magnitude, (IntegerValue{ UINT32_MAX, UINT32_MAX }));
			EXPECT_EQ(std::get<IntegerConstant>(returned(program, "remainder").numericConstant).magnitude, (IntegerValue{ 0 }));
			EXPECT_TRUE(returned(program, "nan").invalidNumericCast);
			EXPECT_TRUE(returned(program, "infinity").invalidNumericCast);
			EXPECT_EQ(std::get<double>(returned(program, "midpoint").numericConstant), 1.);
			EXPECT_EQ(std::get<double>(returned(program, "above").numericConstant), 1.0009765625);
			EXPECT_TRUE(std::signbit(std::get<double>(returned(program, "negativeZero").numericConstant)));
			EXPECT_TRUE(returned(program, "invalid").invalidNumericCast);
			EXPECT_FALSE(returned(program, "dynamic").invalidNumericCast);
			EXPECT_EQ(std::get<IntegerConstant>(returned(program, "nullable").numericConstant), (IntegerConstant{ { 127 } }));
			expectError("fn<int> value(int x) = x / 0;", Code::IntegerZeroDivisor);
			expectError("fn<int<8>> value() = int<8>::min % -1;", Code::IntegerDivisionOverflow);
		}

		TEST (SemanticValues, ResolvesConstantEnumFieldsIndependentlyOfDeclarationOrder) {
			const CheckedProgram program = checkSource(R"(fn shape(int[SIZE] row) {}
const int SIZE = Choice.First.code;
const bool FLAG = Choice.Second.active;
typedef<enum> Choice(pub int code, pub int copy, pub bool active = 42) {
    pub First(2, SIZE), pub Second(3, 4);
}
const int COPY = Choice.First.copy;
fn<int> value() = COPY;
fn<bool> flag() = FLAG;
)");
			const auto          &shape   = program.units.front()->getGlobals().at("shape").front();
			EXPECT_EQ(program.declarations.at(&shape).parameters.front().arrayExtent(), 2u);
			EXPECT_EQ(returned(program).numericConstant, NumericConstant(IntegerConstant{ { 2 } }));
			EXPECT_EQ(returned(program, "flag").numericConstant, NumericConstant(IntegerConstant{ { 1 } }));
			expectError("const int N = E.A.code; typedef<enum> E(pub int code) { pub A(N); }", Code::ConstantCycle);
			expectError("typedef<enum> E(pub int code = N) { pub A; } const int N = E.A.code;", Code::ConstantCycle);
			expectError("const int N = E.A.code; typedef<enum> E(pub int code) { pub A; }", Code::InvalidEnumMember);
			expectError("typedef<enum> E(int code = 1) { pub A; } const int N = E.A.code;", Code::PrivateClassMember);
		}

		TEST (SemanticValues, PreservesEnumTypeVisibilityAndRuntimeOperatorsInConstants) {
			const std::string color = "typedef<enum> Color(pub int code = 1) { Hidden, pub Blue; } ";
			expectError(color + "const Color C = Color.Hidden;", Code::PrivateClassMember);
			expectError(color + "typedef<enum> Other { pub Blue; } const Color C = Other.Blue;", Code::TypeMismatch);
			expectError(color + "const Color C = Color.Blue; fn f(int[C] row) {}", Code::InvalidArray);
			expectError(color + "fn<int> read() = 1; const Color C = Color::values[read()];", Code::InvalidConstant);
			for (const std::string index : { "-1", "Color::values::size", "unsigned int<97>::max" })
				expectError(color + "const Color C = Color::values[" + index + "];", Code::InvalidIndex);
			expectError(color + "fn<Color> read() = Color.Blue; const int N = read().code;", Code::InvalidConstant);
			expectError(color + "fn<Color> read() = Color.Blue; const string N = read()::name;", Code::InvalidConstant);
			expectError("typedef<enum> E { pub A; pub operator<int> ->() = 42; } const int N = E.A -> int;", Code::InvalidConstant);
			expectError("typedef<enum> E { pub A; pub operator ==(E x) = false; } const bool B = E.A == E.A;", Code::InvalidConstant);
			expectError(R"(typedef<enum> E { pub A; pub operator ::name() -> string = "other"; } const usize N = E.A::name::size;)", Code::InvalidConstant);
		}

		TEST (SemanticValues, RecognizesOnlyStableEnumTagsAndNamesInConstraintsAndIndices) {
			const std::string color = "typedef<enum> Color { Hidden, pub Blue, pub Café; } ";
			EXPECT_NO_THROW(checkSource(color + R"(fn<int> f(int?[] a) {
    usize n { .constraint = Color::values::size..=Color.Café::name::size } = 4;
    if (a[Color.Café::name::size] == null) return 0;
    return a[4];
})"));
			expectError(color + "fn f() { int n { .constraint = 0..=(Color.Blue -> int) } = 2; }", Code::BindingConstraintViolation);
			expectError(color + "fn f(Color c) { int n { .constraint = 0..=(c -> int) } = 1; }", Code::InvalidBindingConstraint);
			expectError(color + "fn<int> f(Color c, int?[] a) { if (a[c::name::size] == null) return 0; return a[4]; }", Code::ReturnType);
			expectError(color + "fn<int> f(int?[] a) { if (a[Color.Blue -> int] == null) return 0; a[1] = null; return a[1]; }", Code::ReturnType);
		}

		TEST (SemanticValues, EnumConstantsAreCheckedInSourceOrderAndDefaultsAreRetained) {
			const CheckedProgram                   program = checkSource(R"(typedef<enum> E (pub int<8> code = 7, pub int?[2] row = [null, 1]) {
    ZED(3), ALPHA;
})");
			const Symbol                          &owner   = program.units.front()->getGlobals().at("E").front();
			const auto                            *decl    = static_cast<const EnumDeclaration *>(std::get<const TypeDeclaration *>(owner.declaration));
			const std::vector<const Expression *> &zed     = program.enumPayloads.at(&owner.members.at("ZED").front());
			ASSERT_EQ(zed.size(), 2u);
			EXPECT_EQ(zed[0], decl->cases.front().values.front().get());
			EXPECT_EQ(zed[1], decl->fields[1].defaultValue.get());
			expectError("fn<int> other() = 1;\ntypedef<enum> E (int n) { A(other()); }", Code::InvalidEnumMember);
			expectError("typedef<enum> E (int n) { A(1 + 2); }", Code::InvalidEnumMember);
			expectError("typedef<enum> E (int<8> n) { A(127.99 -> float<16> -> int<8>); }", Code::InvalidCast);
			expectError("typedef<enum> E (int<8> n) { A(128); }", Code::IntegerRange);
			expectError("typedef<enum> E (int[2] n) { A([1]); }", Code::InvalidArray);
		}

		TEST (SemanticValues, EnumCasePayloadsRequireAccessibleCasesOfTheDeclaredType) {
			const std::string color = "typedef<enum> Color(pub int code = 1) { pub Red, Hidden; } ";
			expectError(color + "typedef<enum> Other { pub Red; } typedef<enum> E(Color tint) { A(Other.Red); }", Code::InvalidEnumMember);
			expectError(color + "typedef<enum> E(Color tint = Color.Hidden) { A; }", Code::PrivateClassMember);
			expectError(color + "typedef<enum> E(int n = Color.Red) { A; }", Code::InvalidEnumMember);
			expectError(color + "typedef<enum> E(int n = Color.Red.code) { A; }", Code::InvalidEnumMember);
			expectError(color + "fn<Color> choose() = Color.Red; typedef<enum> E(Color tint) { A(choose()); }", Code::InvalidEnumMember);
			expectError(color + "typedef<enum> E(int n = [Color.Red] -> int) { A; }", Code::InvalidCast);
			expectError("typedef<enum> Color { pub Red; pub operator<int> ->() = 7; } typedef<enum> E(int n = Color.Red -> int) { A; }",
			            Code::InvalidEnumMember);
		}

		TEST (SemanticValues, EnumHeaderPayloadsRejectWritesThroughInlineFieldsAndElements) {
			const std::string header = "typedef<struct> Pair { pub int n; } "
			                           "typedef<enum> E(pub { Pair pair = {1}, int[2] row = [1, 2] }) { pub A; ";
			expectError(header + "mt change() { row[0]++; } }", Code::InvalidFieldTarget);
			expectError(header + "mt change() { pair.n = 2; } }", Code::InvalidFieldTarget);
			expectError(header + "mt change() { self.pair.n = 2; } }", Code::InvalidFieldTarget);
			expectError("typedef<enum> E(pub def<int> legacy) { A(1); mt change() { legacy++; } }", Code::InvalidFieldTarget);
		}

		TEST (SemanticValues, OverloadTrialsCheckConstantArithmeticAtEachParameterWidth) {
			for (unsigned const u_bits : { 32u, 64u }) {
				const CheckedProgram cp_program = checkSource(R"(fn<bool> pick(int<8> n) = false;
fn<string> pick(bool flag ?: false, int<16> n) = "wide";
fn<string> quotient() = pick(n = -128 / -1);
fn<string> remainder() = pick(n = -128 % -1);
typedef<class> Offset {
    pub operator +(int<8> n) -> bool = false;
    pub operator +(int<16> n) -> string = "wide";
}
fn<string> offset(Offset value) = value + (-128 / -1);
fn<bool> limits(Range<float<16>> r) = false;
fn<string> limits(Range<float<64>> r) = "wide";
fn<string> finite() = limits(0.0 .. (50000.0 * 2.0));)",
				                                              { .sizeBits = u_bits }, STANDARD_LIBRARY);
				const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
				for (const std::string s_name : { "quotient", "remainder" }) {
					const auto           &ce_call = dynamic_cast<const CallExpression &>(bodyExpression(ss_globals.at(s_name).front()));
					const ExpressionInfo &ei_call = cp_program.expressions.at(&ce_call);
					EXPECT_EQ(ei_call.argumentContract, &ss_globals.at("pick")[1]);
					EXPECT_EQ(ei_call.parameterForArgument, (std::vector<std::size_t>{ 1 }));
					EXPECT_EQ(ei_call.omittedParameters, (std::vector<std::size_t>{ 0 }));
					const ExpressionInfo &ei_argument = cp_program.expressions.at(ce_call.suppliedArguments.front().expression.get());
					EXPECT_EQ(ei_argument.types.front().width, 16u);
					EXPECT_EQ(std::get<IntegerConstant>(ei_argument.numericConstant).magnitude, IntegerValue{ s_name == "quotient" ? 128u : 0u });
				}
				EXPECT_EQ(returned(cp_program, "offset").argumentContract, &ss_globals.at("Offset").front().members.at(std::string(toString(OPlus)))[1]);
				EXPECT_EQ(returned(cp_program, "finite").argumentContract, &ss_globals.at("limits")[1]);
			}
			expectError("fn take(int<8> n) {}\nfn f() { take(-128 % -1); }", Code::NoMatchingCall);
			expectError("fn take(int<8> n) {}\nfn take(int<16> n) {}\nfn f() { take(2 / 0); }", Code::IntegerZeroDivisor);
			expectError("fn take(int<8> n) {}\nfn take(int<16> n) {}\nfn f() { take(12); }", Code::AmbiguousCall);
		}

		TEST (SemanticValues, OrdinaryMatchesPrecedeContextualTrialsAndTrialsRetypeEveryArgument) {
			const CheckedProgram cp_program = checkSource(R"(fn<bool> probe(float x, int<8> n) = false;
fn<string> probe(float<16> x, int<16> n) = "half";
fn<string> replay(float<16> h) = probe(h + 0.5, 2);
fn<string> accept(float x, int? n) = "natural";
fn<bool> accept(float<16> x, int<16> n) = false;
fn<string> ordinary(float<16> h) = accept(h + 0.5, 2);)");
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			EXPECT_EQ(returned(cp_program, "replay").argumentContract, &ss_globals.at("probe")[1]);
			EXPECT_EQ(returned(cp_program, "ordinary").argumentContract, &ss_globals.at("accept").front());
			const std::string s_group = "fn take(int<8> n) {}\nfn take(int<16> n) {}\n";
			expectError(s_group + "fn f() { take(if(1) { 2; } else { 3; }); }", Code::NoMatchingCall);
			expectError(s_group + "fn f() { take((if(1) { 2; } else { 3; }).abs()); }", Code::NonBooleanCondition);
		}

		TEST (SemanticValues, DecimalExponentsRoundAtTheDestinationWidth) {
			const CheckedProgram program = checkSource(R"(
fn<float<16>> tie() = 100048828125e-11;
fn<float<16>> above() = 1000488281250000001e-18;
fn<float<16>> below() = 1000488281249999999E-18;
fn<float<16>> tiny() = 2.98023223876953125e-8;
fn<float<16>> smallest() = 2.9802322387695312500000000001e-8;
fn<float<16>> high() = 6.5519999999999999999999e4;
fn<float> single() = 16777217e0;
fn<float<64>> wide() = 16777217e0;
fn<float<64>> underflow() = -1e-9999999999999999999999;
)");
			const auto           value   = [&] (const char *name) { return std::get<double>(returned(program, name).numericConstant); };
			EXPECT_EQ(value("tie"), 1.);
			EXPECT_EQ(value("above"), 1.0009765625);
			EXPECT_EQ(value("below"), 1.);
			EXPECT_EQ(value("tiny"), 0.);
			EXPECT_EQ(value("smallest"), 0x1p-24);
			EXPECT_EQ(value("high"), 65504.);
			EXPECT_EQ(value("single"), 16777216.);
			EXPECT_EQ(value("wide"), 16777217.);
			EXPECT_EQ(value("underflow"), 0.);
			EXPECT_TRUE(std::signbit(value("underflow")));
			expectError("fn<float<16>> f() = 6.552e4;", Code::FloatRange);
			expectError("fn<float> f() = 1e9999999999999999999999;", Code::FloatRange);
			expectError("fn<float<64>> f() = 0.5e500;", Code::FloatRange);
			expectError("fn<bool> f(float<16> n) = n == 7e4;", Code::FloatRange);
			expectError("fn<bool> f(float<16> n) = (null ?: 7e4) == n;", Code::FloatRange);
		}

		TEST (SemanticValues, FloatingLiteralContextIsIndependentOfIntegerPeers) {
			const CheckedProgram  cp_program = checkSource(R"(fn<bool> take(float<64> x) = true;
fn<bool> value(int<8> i) = take((1 + i) + 16777217.0);
fn<float<64>> reversed(int<8> i) = 16777217.0 + (1 + i);
fn<float> natural(float<16> h) { def v = h + 1.0; return v; }
fn<float<16>> narrow(float<16> h) = h + 1.0;
fn<bool> compare(int<64> n) = (2147483648 + 1) < n;)");
			const SymbolScope    &ss_globals = cp_program.units.front()->getGlobals();
			const CallExpression &ce_call    = dynamic_cast<const CallExpression &>(bodyExpression(ss_globals.at("value").front()));
			const auto           &be_sum     = dynamic_cast<const BinaryExpression &>(*ce_call.suppliedArguments.front().expression);
			EXPECT_EQ(cp_program.expressions.at(be_sum.left.get()).types.front().width, 8u);
			EXPECT_EQ(cp_program.expressions.at(&be_sum).types.front().width, 64u);
			EXPECT_EQ(std::get<double>(cp_program.expressions.at(be_sum.right.get()).numericConstant), 16777217.);
			EXPECT_EQ(returned(cp_program, "narrow").types.front().width, 16u);
			expectError("fn<float<64>> f(float x) = x + 1.0;", Code::ReturnType);
			expectError("fn<float<64>> f(int<8> x) = (128 + x) + 1.0;", Code::IntegerRange);
		}

		TEST (SemanticValues, FloatingArithmeticUsesThePromotedOperandWidth) {
			const CheckedProgram program = checkSource(R"(fn<float<64>> left(float<16> h, float<64> d) = (h + d) + 1.0001;
fn<float<64>> right(float<16> h, float<64> d) = (d + h) + 1.0001;
fn<float<64>> reversed(float s, float<64> d) = 16777217.0 + (s + d);
fn<float> mixed(float<16> h, int n) = (h + n) + 70000.0;
fn<float> mixedLiteral(float<16> h) = (h + 1) + 70000.0;
fn<int<8>> fallback() = (null ?: 42) + 0;
fn<float<64>> inferred(float<64> d) { def result = d + 1e100; return result; }
fn<float<64>> tiny(float<64> d) { def result = 5e-324 - d; return result; })");
			for (const char *name : { "left", "right", "reversed" }) {
				SCOPED_TRACE(name);
				const auto &sum      = dynamic_cast<const BinaryExpression &>(returnedExpression(program, name));
				const bool  reversed = std::string_view(name) == "reversed";
				const auto &literal  = program.expressions.at(reversed ? sum.left.get() : sum.right.get());
				EXPECT_EQ(literal.types.front().width, 64u);
				EXPECT_EQ(std::get<double>(literal.numericConstant), reversed ? 16777217. : 1.0001);
			}
			expectError("fn f(float s) { def v = s + 1e100; }", Code::FloatRange);
			expectError("fn f(float<64> d, float s) { def v = d + (s + 1e100); }", Code::FloatRange);
		}

		TEST (SemanticValues, FloatingLiteralCastsRoundDirectlyAtTheTargetWidth) {
			const CheckedProgram program = checkSource(R"(fn<float<64>> wide() = 16777217.0 -> float<64>;
fn<float<64>> negative() = -1e100 -> float<64>;
fn<float<16>> half() = 1.000488281250000001 -> float<16>;
fn<float<64>> converted() = 16777217.0 -> float -> float<64>;)");
			EXPECT_EQ(std::get<double>(returned(program, "wide").numericConstant), 16777217.);
			EXPECT_EQ(std::get<double>(returned(program, "negative").numericConstant), -1e100);
			EXPECT_EQ(std::get<double>(returned(program, "half").numericConstant), 1.0009765625);
			EXPECT_EQ(std::get<double>(returned(program, "converted").numericConstant), 16777216.);
			expectError("fn<float<64>> f() = 1e500 -> float<64>;", Code::FloatRange);
		}

		TEST (SemanticValues, NestedArithmeticUsesTheSelectedOperatorResultAsItsPeer) {
			std::string s_source = "typedef<class> Offset { pub operator +(int<64> n) -> int<64> = n; }\nfn<int<64>> value(Offset base) = base";
			for (unsigned u_term = 0; u_term < 100; ++u_term) s_source += " + 1";
			s_source += " + 2147483648;";
			const CheckedProgram cp_program = checkSource(s_source);
			EXPECT_EQ(returned(cp_program).types.front().width, 64u);
		}

		TEST (SemanticValues, ArrayInferenceUsesTypedBranchTailsBeforeDefaultingLiterals) {
			const CheckedProgram cp_program = checkSource(R"(fn<bool> use(int[] row) = false;
fn<string> use(int<64>[] row) = "wide";
fn<string> wide(bool flag) = use([2147483648, if(flag) { int<64> n = 2; n; } else { 1; }]);
fn<bool> ordinary() = use([1, 2]);
fn matrix(int<64> n) { def rows = [[1, 2], [3, n]]; }
fn ranges(Range<int<64>> r) { def intervals = [1 .. 2, r]; }
)", {}, STANDARD_LIBRARY);
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			EXPECT_EQ(returned(cp_program, "wide").argumentContract, &ss_globals.at("use")[1]);
			EXPECT_EQ(returned(cp_program, "ordinary").argumentContract, &ss_globals.at("use").front());
			const auto it_rows = std::ranges::find_if(cp_program.localTypes, [] (const decltype(cp_program.localTypes)::value_type &entry) {
				return entry.first->getLexeme() == "rows";
			});
			ASSERT_NE(it_rows, cp_program.localTypes.end());
			EXPECT_EQ(it_rows->second.spelling(), "int<64>[2][2]");
			expectError("fn f(int<64> n) { def rows = [[1], [2,n]]; }", Code::InvalidArray);
			expectError("fn f(float<64> wide) { def vals = [1.0,wide]; }", Code::InvalidArray);
		}

		TEST (SemanticValues, ArrayEqualityChecksFloatingLiteralsAtThePeerElementWidth) {
			const CheckedProgram cp_program = checkSource(R"(fn<bool> left(float<16>[]? row) = [1.000488281250000001, -0.0] == row;
fn<bool> right(float<16>[]? row) = row != [1.000488281250000001, -0.0];
fn<bool> nested(float<64> wide) = [[16777217.0]] == [[wide]];
fn<float<16>[]> choose(int<8> n) = [0.0];
fn<float<64>[]> choose(int<16> n) = [0.0];
fn<bool> selected() = [16777217.0] == choose(300);)");
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			for (const std::string s_name : { "left", "right" }) {
				const auto           &be_compare = dynamic_cast<const BinaryExpression &>(bodyExpression(ss_globals.at(s_name).front()));
				const auto           &al_row     = dynamic_cast<const ArrayLiteral &>(s_name == "left" ? *be_compare.left : *be_compare.right);
				const ExpressionInfo &ei_first   = cp_program.expressions.at(al_row.elements[0].get()),
				                     &ei_zero    = cp_program.expressions.at(al_row.elements[1].get());
				EXPECT_EQ(ei_first.types.front().width, 16u);
				EXPECT_EQ(std::get<double>(ei_first.numericConstant), 1.0009765625);
				EXPECT_EQ(ei_zero.types.front().width, 16u);
				EXPECT_TRUE(std::signbit(std::get<double>(ei_zero.numericConstant)));
			}
			const BinaryExpression &be_nested = dynamic_cast<const BinaryExpression &>(bodyExpression(ss_globals.at("nested").front()));
			const auto             &al_outer  = dynamic_cast<const ArrayLiteral &>(*be_nested.left);
			const auto             &al_inner  = dynamic_cast<const ArrayLiteral &>(*al_outer.elements.front());
			const ExpressionInfo   &ei_wide   = cp_program.expressions.at(al_inner.elements.front().get());
			EXPECT_EQ(ei_wide.types.front().width, 64u);
			EXPECT_EQ(std::get<double>(ei_wide.numericConstant), 16777217.);
			const BinaryExpression &be_selected = dynamic_cast<const BinaryExpression &>(bodyExpression(ss_globals.at("selected").front()));
			const auto             &al_selected = dynamic_cast<const ArrayLiteral &>(*be_selected.left);
			EXPECT_EQ(cp_program.expressions.at(be_selected.right.get()).argumentContract, &ss_globals.at("choose")[1]);
			EXPECT_EQ(std::get<double>(cp_program.expressions.at(al_selected.elements.front().get()).numericConstant), 16777217.);
			expectError("fn<bool> f(float<16>[] row) = row == [70000.0];", Code::FloatRange);
			expectError("fn<bool> f(float<16>[] row, float<64> wide) = [wide] == row;", Code::InvalidArray);
		}

		TEST (SemanticValues, RangeComparisonsRecordTheSelectedEndpointType) {
			const CheckedProgram cp_program = checkSource(R"(fn<bool> stored(Range<float<64>> r) = 16777217.0 == r;
fn<bool> inlineRange(float<16> high) = (1.000488281250000001 ..= high) != -0.0;
fn<bool> conditional(bool flag, Range<int<8>> r) = (if(flag) 0..3 else 1..4) == r;
fn<bool> exiting() = (if(true) { return true; } else { false; }) == 1..2;
typedef<struct> Cursor { pub operator ..(int last) -> Range<int<8>> = 0..1; }
fn<bool> overloaded(Cursor cur) = (cur .. 2) == 1;)", {}, STANDARD_LIBRARY);
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			const std::function  comparison = [&] (const std::string &name) -> const BinaryExpression  &{
				return dynamic_cast<const BinaryExpression &>(bodyExpression(ss_globals.at(name).front()));
			};
			const BinaryExpression &be_stored = comparison("stored"), &be_inline = comparison("inlineRange"), &be_conditional = comparison("conditional");
			const ExpressionInfo   &ei_wide = cp_program.expressions.at(be_stored.left.get()), &ei_zero = cp_program.expressions.at(be_inline.right.get());
			EXPECT_EQ(cp_program.expressions.at(&be_stored).range, RangeOperation::Membership);
			EXPECT_EQ(ei_wide.types.front().width, 64u);
			EXPECT_EQ(std::get<double>(ei_wide.numericConstant), 16777217.);
			EXPECT_EQ(cp_program.expressions.at(&be_inline).range, RangeOperation::Membership);
			EXPECT_EQ(ei_zero.types.front().width, 16u);
			EXPECT_TRUE(std::signbit(std::get<double>(ei_zero.numericConstant)));
			const auto           &be_bounds = dynamic_cast<const BinaryExpression &>(*be_inline.left);
			const ExpressionInfo &ei_low    = cp_program.expressions.at(be_bounds.left.get());
			EXPECT_EQ(cp_program.expressions.at(&be_bounds).range, RangeOperation::Construct);
			EXPECT_EQ(ei_low.types.front().width, 16u);
			EXPECT_EQ(std::get<double>(ei_low.numericConstant), 1.0009765625);
			EXPECT_EQ(cp_program.expressions.at(&be_conditional).range, RangeOperation::Equal);
			EXPECT_EQ(cp_program.expressions.at(be_conditional.left.get()).types.front().arguments().front().width, 8u);
			EXPECT_FALSE(returned(cp_program, "exiting").fallsThrough);
			const BinaryExpression &be_overloaded = comparison("overloaded");
			EXPECT_EQ(cp_program.expressions.at(be_overloaded.left.get()).argumentContract,
			          &ss_globals.at("Cursor").front().members.at(std::string(toString(ORange))).front());
			EXPECT_EQ(cp_program.expressions.at(be_overloaded.right.get()).types.front().width, 8u);
		}

		TEST (SemanticValues, NullableRangeEqualityRequiresMatchingEndpointTypes) {
			const CheckedProgram cp_program = checkSource(R"(fn<bool> both(Range<int<65>>? left, Range<int<65>>? right) = left == right;
fn<bool> mixed(Range<int<65>> left, Range<int<65>>? right) = left != right;)", {}, STANDARD_LIBRARY);
			EXPECT_EQ(returned(cp_program, "both").range, RangeOperation::Equal);
			EXPECT_EQ(returned(cp_program, "mixed").range, RangeOperation::Equal);
			expectError("fn<bool> f(Range<int<65>>? a, Range<int<64>>? b) = a == b;", Code::IncomparableTypes, STANDARD_LIBRARY);
			expectError("fn<bool> f(Range<int>? a, Range<unsigned int>? b) = a != b;", Code::IncomparableTypes, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, ColonSelectsValueMembershipOrAnExplicitOperator) {
			const CheckedProgram cp_program = checkSource(R"(typedef<struct> Bag { pub operator :(int n, self) = true; }
fn<bool> stored(int<8> n, Range<int<8>> bounds) = n : bounds;
fn<bool> inlineRange(float<16> n) = n : 0.0..1.0;
fn<bool> custom(int n, Bag bag) = n : bag;
fn<bool> typeTest(int n) = n is int;)", {}, STANDARD_LIBRARY);
			EXPECT_EQ(returned(cp_program, "stored").range, RangeOperation::Membership);
			EXPECT_EQ(returned(cp_program, "inlineRange").range, RangeOperation::Membership);
			EXPECT_EQ(returned(cp_program, "typeTest").testedType, ResolvedType(KInteger));
			const Symbol &sym_bag = cp_program.units.front()->getGlobals().at("Bag").front();
			EXPECT_EQ(returned(cp_program, "custom").argumentContract, &sym_bag.members.at(std::string(toString(OColon))).front());
			EXPECT_FALSE(returned(cp_program, "custom").range);
			expectError("fn<bool> f(Range<int> r) = r : 16;", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(Range<int> a, Range<int> b) = a : b;", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(int n) = n : 16;", Code::InvalidRangeMembership);
			expectError("fn<bool> f(int<8> n, Range<int<16>> r) = n : r;", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(Range<int>? r) = 16 : r;", Code::NullablePayloadAccess, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, IsSelectsInlineMembershipWithoutChangingNamedTypeTests) {
			const CheckedProgram program = checkSource(R"(
fn<bool> literal(int<8> n) = n is -128..=127;
fn<bool> indexed(int n, int[] limits) = n is limits[0]..limits[1];
fn<bool> converted(int n, int<8> low) = n is low -> int..=42;
fn<bool> generic<T>(T n) = n is T -> bool;
typedef<enum> Color { pub Blue; }
fn<bool> named(Color n) = n is Color -> bool;
)",
			                                           {}, STANDARD_LIBRARY);
			for (const char *name : { "literal", "indexed", "converted" }) EXPECT_EQ(returned(program, name).range, RangeOperation::Membership);
			EXPECT_EQ(returned(program, "named").types.front(), ResolvedType(KBoolean));
			expectError("fn<bool> f(Range<int> r, int n) = r is n;", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(Range<int> a, Range<int> b) = a is b;", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(int n) = n is 0.0..1.0;", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(Range<int>? r) = 42 is r;", Code::NullablePayloadAccess, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, RangeConstantsPreserveEndpointTypesAndAreReadOnly) {
			const std::string    source  = "const Range<int> R = 1..=3;\n";
			const CheckedProgram program = checkSource(source + R"(
const Range<int> COPY = if (2 is R) R else 0..0;
const int END = COPY.end;
const bool MATCH = (1..=3) == R && R != 0 && R.inclusive;
fn<int> read(int?[] row) { if (row[R.start] == null) return 0; return row[1]; }
fn copy() { def local = R; local.end++; }
)",
			                                           {}, STANDARD_LIBRARY);
			const auto          &globals = program.units.front()->getGlobals();
			const auto          &range   = std::get<RangeConstant>(program.constants.at(&globals.at("COPY").front()));
			EXPECT_EQ(range.lower, NumericConstant(IntegerConstant{ { 1 } }));
			EXPECT_EQ(range.upper, NumericConstant(IntegerConstant{ { 3 } }));
			EXPECT_TRUE(range.upperInclusive);
			EXPECT_EQ(std::get<NumericConstant>(program.constants.at(&globals.at("MATCH").front())), NumericConstant(IntegerConstant{ { 1 } }));
			expectError(source + "fn f() { R.end++; }", Code::ImmutableBinding, STANDARD_LIBRARY);
			expectError(source + "fn f() { R.inclusive = false; }", Code::ImmutableBinding, STANDARD_LIBRARY);
			expectError(source + "fn<int<3>> f(int<3> x) = x << R.end;", Code::ShiftCountOutOfRange, STANDARD_LIBRARY);
			expectError("const Range<int>? R = 1..3;", Code::InvalidConstant, STANDARD_LIBRARY);
			expectError("const Range<int> A = 1..B.end; const Range<int> B = A;", Code::ConstantCycle, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, RangeConstantsValidateEveryEvaluatedEndpoint) {
			const std::string source = "fn<int> read() = 1; fn<Range<int>> bounds() = 1..3;\n";
			for (const char *declaration : { "const Range<int> R = 0..read();", "const bool B = (0..3) == (1..read());", "const bool M = 2 is bounds();",
			                                 "const int N = bounds().end;" }) {
				SCOPED_TRACE(declaration);
				expectError(source + declaration, Code::InvalidConstant, STANDARD_LIBRARY);
			}
			EXPECT_NO_THROW(checkSource(source + "const Range<int> R = if (true) 1..2 else bounds();", {}, STANDARD_LIBRARY));
			expectError("const Range<float> R = 0.0..(if (true) 1.0 / 0.0 else 1.0);", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("const bool B = 1.0 : 0.0..(2.0 ** 1000.0);", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("const Range<float<16>> R = {0.0, 7e4, true};", Code::FloatRange, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, ChecksFiniteRangeBoundsOnlyOnEvaluatedConstantPaths) {
			const auto program = checkSource(R"(const bool SKIP = true || (1.0 : 0.0..(1.0 / 0.0));
const bool OFF = false && (((0.0 / 0.0)..1.0) == 1.0);
const Range<float> R = if (OFF) ({(0.0 / 0.0), 2.0, true}) else if (SKIP) 1.0..2.0 else 1.0..(1.0 / 0.0);
fn<float> value() = R.end;
)",
			                                 {}, STANDARD_LIBRARY);
			EXPECT_EQ(returned(program).numericConstant, NumericConstant(2.0));
			expectError("const Range<float> R = if (false) 1.0..2.0 else 1.0..(1.0 / 0.0);", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("const Range<float> R = if (true) ({(0.0 / 0.0), 2.0, true}) else 1.0..2.0;", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("const bool B = false || (1.0 : 0.0..(1.0 / 0.0));", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("const bool B = true && (((0.0 / 0.0)..1.0) == 1.0);", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("const Range<float> R = if (true) 1.0..2.0 else 1.0..true;", Code::InvalidRangeValue, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, RangeMembershipValidatesExactTypesAndTargetLimits) {
			const std::string s_endpoint = "fn<bool> f(float<16> x, float<64> high) = x == 0.0..high;";
			try {
				checkSource(s_endpoint, {}, STANDARD_LIBRARY);
				FAIL() << "Expected an endpoint type mismatch";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::InvalidRangeMembership);
				ASSERT_FALSE(error.getSourceLabels().empty());
				const TokenSpan &ts_bound = error.getSourceLabels().front().span;
				EXPECT_EQ(ts_bound.startCol, s_endpoint.rfind("high") + 1);
				EXPECT_EQ(ts_bound.endCol, s_endpoint.find(';') + 1);
			}
			expectError("fn<bool> f(float<16> x, float<64> high) = (x..1.0) == (0.0..high);", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("fn<bool> f(float<16> x) = x == (0.0 .. (50000.0 * 2.0));", Code::InvalidRangeMembership, STANDARD_LIBRARY);
			expectError("fn<bool> f(int<8> low) = (low..true) == 128;", Code::IntegerRange, STANDARD_LIBRARY);
			expectError("fn<bool> f(float<16> x) = (if(true) 1.0 else x) == 0.0..1.5;", Code::BranchTypeMismatch, STANDARD_LIBRARY);
			expectError("fn accept(bool ok) {}\nfn f(Range<int<8>> r) { accept(r != 128); }", Code::IntegerRange, STANDARD_LIBRARY);
			expectError("fn<bool> f(Range<int<8>>? r) = 1 == r;", Code::NullablePayloadAccess, STANDARD_LIBRARY);
			const std::string s_source = "fn<bool> f(Range<usize> r) = 4294967296 == r;";
			EXPECT_NO_THROW(checkSource(s_source, { 64 }, STANDARD_LIBRARY));
			try {
				checkSource(s_source, { .sizeBits = 32 }, STANDARD_LIBRARY);
				FAIL() << "Expected the 32-bit endpoint limit";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::IntegerRange);
			}
		}

		TEST (SemanticValues, NullableFallbacksCarryTheDestinationIntoEachBranch) {
			const CheckedProgram cp_program = checkSource(R"(fn<int?> value(bool flag, int? x) = x ?: if(flag) { null; } else { 2; };
fn<int?[]> row(bool flag) = [if(flag) { null; } else { 2; }];
fn<int?> left(bool flag, int? x) = (if(flag) { x; } else { null; }) ?: 5;
fn broadcast(bool flag, int? x) { int? a, b = 1; a, b = x ?: if(flag) { null; } else { 2; }; }
)");
			EXPECT_TRUE(returned(cp_program).types.front().nullable());
			EXPECT_TRUE(returned(cp_program, "row").types.front().element().nullable());
			EXPECT_EQ(returned(cp_program, "left").types.front(), ResolvedType(KInteger));
			expectError("fn f(bool flag) { def x = [if(flag) { null; } else { 3; }]; }", Code::ExplicitNullableType);
			expectError("fn f(int? x) { x ?: true; }", Code::InvalidElvis);
			expectError("fn f() { null ?: null; }", Code::ExplicitNullableType);
		}

		TEST (SemanticValues, RangeCompoundStepsRetainTheirTypedUpdate) {
			const CheckedProgram cp_program = checkSource("fn f() { for (float i <- 0.0 .. 4.0; i += 1) {} }", {}, STANDARD_LIBRARY);
			const ForStatement &loop = firstLoop(cp_program, "f");
			ASSERT_EQ(cp_program.iterations.at(&loop).kind, IterationKind::Range);
			ASSERT_TRUE(loop.stepper);
			const ForStepper &fs_step = *loop.stepper;
			ASSERT_TRUE(fs_step.compound);
			EXPECT_EQ(fs_step.compound->op.getOperator(), OPlus);
			EXPECT_EQ(cp_program.expressions.at(fs_step.update()).types.front(), ResolvedType(KFloat));
			EXPECT_EQ(cp_program.expressions.at(fs_step.value.get()).types.front(), ResolvedType(KInteger));
			expectError("fn f() { for (float i <- 0.0 .. 4.0; i = 1) {} }", Code::TypeMismatch, STANDARD_LIBRARY);
			expectError("fn f() { for (float<16> i <- 0.0 .. 4.0; i += 1) {} }", Code::TypeMismatch, STANDARD_LIBRARY);
			expectError("fn f() { for (int i <- 0 .. 4; i /= 0) {} }", Code::IntegerZeroDivisor, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, TypedLoopSourcesDistinguishRangesFromArrays) {
			const CheckedProgram program = checkSource(R"(fn stored(Range<int<8>> r) { for (int<8> n <- (null ?: r)) {} }
fn mixed(bool flag, Range<int<8>> r) { for (int<8> n <- (if (flag) 13..16 else r)) {} }
fn values(bool flag) { for (int<8> n <- (if (flag) [13, 14, 15] else [42])) {} })",
			                                           {}, STANDARD_LIBRARY);
			EXPECT_EQ(program.iterations.at(&firstLoop(program, "stored")).kind, IterationKind::Range);
			EXPECT_EQ(program.iterations.at(&firstLoop(program, "mixed")).kind, IterationKind::Range);
			EXPECT_EQ(program.iterations.at(&firstLoop(program, "values")).kind, IterationKind::Array);
			expectError("fn f(int end) { for (int<8> i <- (0..end)) {} }", Code::InvalidForLoop, STANDARD_LIBRARY);
			expectError("fn f() { for (int<8> i <- (0..128)) {} }", Code::IntegerRange, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, ExplicitStepsRequireRangeSources) {
			expectError("fn f(int[] xs) { for (int x <- xs; x++) {} }", Code::InvalidForLoop);
			expectError("fn f(Range<int>[] xs) { for (def x <- xs; x++) {} }", Code::InvalidForLoop, STANDARD_LIBRARY);
			expectError("using std::collections; using namespace std; fn f(List<int> xs) { for (def x <- xs; x++) {} }", Code::InvalidForLoop,
			            STANDARD_LIBRARY);
			expectError("fn f(Range<int>? xs) { for (int x <- xs; x++) {} }", Code::NullablePayloadAccess, STANDARD_LIBRARY);
		}

		TEST (SemanticValues, KeepsCheckedArrayExtentsAndTheirTypeOrdering) {
			const CheckedProgram program = checkSource(R"(fn sizes(int? n, int[0] zero, int[10] ten, int[2]?[12]? matrix,
    int[18446744073709551615] max, int[1] one, int[2] two, int[] open) {})",
			                                           { .sizeBits = 64 });
			const Symbol        &sizes   = program.units.front()->getGlobals().at("sizes").front();
			const ResultTypes   &types   = program.declarations.at(&sizes).parameters;
			ASSERT_EQ(types.size(), 8u);
			for (std::size_t i = 1; i < types.size(); ++i) EXPECT_LT(types[i - 1], types[i]);
			EXPECT_EQ(types[1].arrayExtent(), 0u);
			EXPECT_EQ(types[3].spelling(), "int[2]?[12]?");
			EXPECT_EQ(types[3].element().arrayExtent(), 2u);
			EXPECT_EQ(types[4].arrayExtent(), UINT64_MAX);
			EXPECT_TRUE(types.back().array());
			EXPECT_FALSE(types.back().arrayExtent());
		}

		TEST (SemanticValues, PreservesWrittenArraySuffixesAndResolvesNullableRows) {
			const CheckedProgram program    = checkSource("fn f(int[0x3]?[2] grid, int[] open) {}");
			const Symbol        &symbol     = program.units.front()->getGlobals().at("f").front();
			const auto          &parameters = std::get<const CallableSignature *>(symbol.declaration)->parameters;
			const TypeReference &written    = parameters.at(0).type;
			EXPECT_EQ(written.getSpelling(), "int[0x3]?[2]");
			const auto &suffixes = written.getArraySuffixes();
			ASSERT_EQ(suffixes.size(), 2u);
			const ParsedArraySuffix &first = suffixes.front();
			if (!first.extent || !first.nullable) FAIL() << "Expected [0x3] followed by '?'";
			EXPECT_EQ(first.brackets.toString(), "1:9-1:14");
			EXPECT_EQ(first.extent->getSpan().toString(), "1:10-1:13");
			EXPECT_EQ(first.nullable->toString(), "1:14-1:15");
			EXPECT_EQ(suffixes[1].brackets.toString(), "1:15-1:18");
			EXPECT_FALSE(suffixes[1].nullable);
			const auto &open = parameters.at(1).type.getArraySuffixes();
			ASSERT_EQ(open.size(), 1u);
			EXPECT_FALSE(open.front().extent);
			EXPECT_EQ(open.front().brackets.toString(), "1:28-1:30");

			const ResolvedType &matrix = program.declarations.at(&symbol).parameters.at(0);
			EXPECT_EQ(matrix.spelling(), "int[3]?[2]");
			ASSERT_EQ(matrix.arrayExtent(), 3u);
			const ResolvedType row = matrix.element();
			ASSERT_TRUE(row.nullable());
			EXPECT_EQ(row.element().arrayExtent(), 2u);
		}

		TEST (SemanticValues, FoldsNamedArrayExtentsInTheirDeclarationScope) {
			const CheckedProgram program    = checkSource(R"(fn shape(int[sizes::Grid.ROWS]?[sizes::COLS] matrix, int[ZERO] empty, int[] open) {}
namespace sizes {
    pub typedef<struct> Grid {
        pub int[ROWS] cells;
        pub const int ROWS = 1 + 1;
    }
    pub const usize COLS = int[WIDTH]::size;
    const usize WIDTH = 3;
}
const usize WIDTH = 99;
const int ZERO = 1 - 1;
typedef<struct> Row {}
fn<usize> extent() = Row[sizes::Grid.ROWS]::size;
fn<usize> indexed(int[1][3] Row, int i) = Row[i]::size;
)");
			const auto          &globals    = program.units.front()->getGlobals();
			const auto          &shape      = globals.at("shape").front();
			const auto          &parameters = program.declarations.at(&shape).parameters;
			EXPECT_EQ(std::get<const CallableSignature *>(shape.declaration)->parameters.front().type.getSpelling(), "int[sizes::Grid.ROWS]?[sizes::COLS]");
			EXPECT_EQ(parameters.at(0).spelling(), "int[2]?[3]");
			EXPECT_EQ(parameters.at(1).arrayExtent(), 0u);
			EXPECT_FALSE(parameters.at(2).arrayExtent());
			const auto &grid = globals.at("sizes").front().members.at("Grid").front();
			EXPECT_EQ(program.declarations.at(&grid.members.at("cells").front()).requireValueType().arrayExtent(), 2u);
			EXPECT_EQ(returned(program, "extent").numericConstant, NumericConstant(IntegerConstant{ { 2 } }));
			EXPECT_FALSE(program.providers.at(&returnedExpression(program, "indexed")).typeReceiver);
		}

		TEST (SemanticValues, ChecksNamedExtentValuesAgainstTheTarget) {
			const std::string    wide    = "fn read(int[COUNT] row) {} const unsigned int<65> COUNT = 4294967296;";
			const CheckedProgram program = checkSource(wide, { .sizeBits = 64 });
			EXPECT_EQ(program.declarations.at(&program.units.front()->getGlobals().at("read").front()).parameters.front().arrayExtent(), UINT64_C(4294967296));
			try {
				checkSource(wide, { .sizeBits = 32 });
				FAIL() << "Expected an oversized named extent";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::InvalidArray);
				EXPECT_EQ(error.getSourceLabels().front().span.toString(), "1:13-1:18");
			}
			expectError("const unsigned int<65> N = 18446744073709551616; fn f(int[N] a) {}", Code::InvalidArray);
			expectError("const int N = -1; fn f(int[N] a) {}", Code::InvalidArray);
			for (const std::string declaration : { "const bool N = true;", "const char N = 'a';", "const float N = 2.0;", "const string N = \"2\";" })
				expectError(declaration + "fn f(int[N] a) {}", Code::InvalidArray);
			expectError("fn f(int[MISSING] a) {}", Code::InvalidArray);
			expectError("const int N = 3; fn f(int N) { int[N] a = [1, 2, 3]; }", Code::InvalidArray);
			expectError("const int N = 2; fn f(int N, int[N] a) {}", Code::InvalidArray);
			expectError("namespace S { pub const int N = 2; } typedef<struct> Box { const int S = 1; int[S::N] a; }", Code::InvalidArray);
			expectError("typedef<struct> Sizes { pub const int N = 2; } typedef<struct> Box { const int Sizes = 1; int[Sizes.N] a; }", Code::InvalidArray);
			expectError("typedef<struct> Box { const int N = 2; } fn f(int[Box.N] a) {}", Code::PrivateClassMember);
			expectError("const int N = 2; fn f(int[N] a) {} fn f(int[2] a) {}", Code::DuplicateFunction);
		}

		TEST (SemanticValues, FoldsKnownMetadataInConstantArrayExtents) {
			for (const unsigned bits : { 32u, 64u }) {
				SCOPED_TRACE(bits);
				const CheckedProgram program    = checkSource(R"(fn shape(int[WORD] row, int[ZERO] empty, int[BITS] bits) {}
const usize WORD = usize?::type::width;
const usize ZERO = int[0]::type::extent + void::type::rank;
const float<16> SAMPLE = 1.0;
const usize BITS = SAMPLE::type::width;
fn<usize> dynamic(typeinfo descriptor) = descriptor::extent;
)",
				                                              { .sizeBits = bits });
				const auto          &shape      = program.units.front()->getGlobals().at("shape").front();
				const auto          &parameters = program.declarations.at(&shape).parameters;
				EXPECT_EQ(parameters.at(0).arrayExtent(), bits);
				EXPECT_EQ(parameters.at(1).arrayExtent(), 0u);
				EXPECT_EQ(parameters.at(2).arrayExtent(), 16u);
				EXPECT_TRUE(std::holds_alternative<std::monostate>(returned(program, "dynamic").numericConstant));
			}
			const CheckedProgram wide = checkSource("const usize N = int[4294967296]::type::extent; fn<usize> value() = N;", { .sizeBits = 64 });
			EXPECT_EQ(returned(wide).numericConstant, NumericConstant(IntegerConstant{ { 0, 1 } }));
			expectError("const usize N = int[]::type::extent;", Code::InvalidMetadataAccess);
			expectError("const usize N = bool::type::width;", Code::InvalidMetadataAccess);
			expectError("fn<typeinfo> read() = int[3]::type; const usize N = read()::extent;", Code::InvalidConstant);
			expectError("fn<int[3]> read() = [1,2,3]; const usize N = (read()::type -> typeinfo)::element::width;", Code::InvalidConstant);
		}

		TEST (SemanticValues, EvaluatesOnlyTheSelectedConstantArm) {
			for (const unsigned bits : { 32u, 64u }) {
				SCOPED_TRACE(bits);
				const CheckedProgram program = checkSource(R"(const usize WIDTH = if (usize::size == 8) 64 else 32;
const int<8> SAMPLE = 42;
const bool MATCH = SAMPLE is Number && SAMPLE is int<8>? && !(SAMPLE is int);
const bool FLAG = if (MATCH) SAMPLE else false;
const string TEXT = if (FLAG) "ok" else "missing";
fn<usize> value() = WIDTH;
fn<bool> flag() = FLAG;
fn<usize> length() = TEXT::size;
)",
				                                           { .sizeBits = bits }, STANDARD_LIBRARY);
				EXPECT_EQ(returned(program).numericConstant, NumericConstant(IntegerConstant{ { bits } }));
				EXPECT_EQ(returned(program, "flag").numericConstant, NumericConstant(IntegerConstant{ { 1 } }));
				EXPECT_EQ(returned(program, "length").numericConstant, NumericConstant(IntegerConstant{ { 2 } }));
			}
			expectError("fn<bool> pick() = true; const int N = if (pick()) 1 else 2;", Code::InvalidConstant);
			expectError("fn<int> read() = 1; const int N = if (true) read() else 2;", Code::InvalidConstant);
			expectError("fn<int> read() = 1; const int N = if (true) { read(); 1; } else 2;", Code::InvalidConstant);
			expectError("fn<int> read() = 1; const bool A = read() is int;", Code::InvalidConstant);
			expectError("const int N = if (true) 1 else false;", Code::BranchTypeMismatch);
			expectError("const int Z = 0; const int N = if (Z == 1) 1 else 1 / Z;", Code::IntegerZeroDivisor);
		}

		TEST (SemanticValues, ChecksIntegerArithmeticOnlyOnEvaluatedConstantPaths) {
			const auto check = [] (const std::string &operation, Code code) {
				SCOPED_TRACE(operation);
				const std::string condition = "(" + operation + " == 0)";
				const std::string flags     = "const bool OFF = false && " + condition + "; const bool ON = true || " + condition + "; ";
				const auto        program   = checkSource(flags + "const int N = if (OFF) " + operation + " else if (ON) 42 else if " + condition + " 0 else " +
				                                          operation + "; fn<int> value() = N;");
				EXPECT_EQ(returned(program).numericConstant, NumericConstant(IntegerConstant{ { 42 } }));
				expectError("const int N = if (false) 42 else " + operation + ";", code);
				expectError("const bool B = true && " + condition + ";", code);
				expectError("const bool B = false || " + condition + ";", code);
			};
			check("1 / 0", Code::IntegerZeroDivisor);
			check("1 % -0", Code::IntegerZeroDivisor);
			check("1 / (1 - 1)", Code::IntegerZeroDivisor);
			check("int::min / -1", Code::IntegerDivisionOverflow);
			check("int::min % -1", Code::IntegerDivisionOverflow);
			check("2 ** -1", Code::NegativeExponent);
			check("1 << 32", Code::ShiftCountOutOfRange);
			expectError("const int N = if (true) 42 else missing / 0;", Code::UnknownName);
			expectError("const int N = if (true) 42 else \"bad\" / 0;", Code::BinaryOperands);
			expectError("fn<int> f() = if (true) 42 else 1 / 0;", Code::IntegerZeroDivisor);
		}

		TEST (SemanticValues, UsesScalarConstantsForSizesLimitsAndIndices) {
			for (const unsigned bits : { 32u, 64u }) {
				SCOPED_TRACE(bits);
				const CheckedProgram program = checkSource(R"(const usize WORD = 1;
const usize BYTES = WORD::max::size;
fn<usize> value() = BYTES;
fn<int> read(int?[] a) {
    if (a['x'::size] == null) return 0;
    return a[4];
})",
				                                           { .sizeBits = bits });
				EXPECT_EQ(returned(program).numericConstant, NumericConstant(IntegerConstant{ { bits / 8 } }));
			}
			expectError("fn<int> read() = 1; const usize N = (read() + 1)::size;", Code::InvalidConstant);
			expectError("fn f() { usize n { .constraint = 0..='x'::size } = 5; }", Code::BindingConstraintViolation);
			expectError("fn<int> f(int?[] a) { if (a['x'::size] == null) return 0; a[4] = null; return a[4]; }", Code::ReturnType);
		}

		TEST (SemanticValues, FoldsConstantStringSizesAndPreservesRuntimeReceivers) {
			for (const unsigned bits : { 32u, 64u }) {
				SCOPED_TRACE(bits);
				const CheckedProgram program = checkSource(R"(fn shape(int[WIDTH] row) {}
const usize WIDTH = TEXT::size + 1;
const string TEXT = "a\0" + "b";
fn<usize> value() = ((TEXT -> string) + "c")::size;
fn<usize> empty() = ""::size;
fn<usize> dynamic(string text) = text::size;
)",
				                                           { .sizeBits = bits });
				const auto          &shape   = program.units.front()->getGlobals().at("shape").front();
				EXPECT_EQ(program.declarations.at(&shape).parameters.front().arrayExtent(), 4u);
				EXPECT_EQ(returned(program).numericConstant, NumericConstant(IntegerConstant{ { 4 } }));
				EXPECT_EQ(returned(program, "empty").numericConstant, NumericConstant(IntegerConstant{ { 0 } }));
				EXPECT_TRUE(std::holds_alternative<std::monostate>(returned(program, "dynamic").numericConstant));
			}
			expectError(R"(fn<string> read() = "abc"; const usize N = read()::size;)", Code::InvalidConstant);
			expectError(R"(fn<string> read() = "abc"; const usize N = ("a" + read())::size;)", Code::InvalidConstant);
			expectError(R"(fn<bool> pick() = true; const usize N = (if (pick()) "ok" else "ok")::size;)", Code::InvalidConstant);
			expectError(R"(const usize N = (if (1 / 0 == 1) "ok" else "ok")::size;)", Code::IntegerZeroDivisor);
		}

		TEST (SemanticValues, RecognizesConstantStringSizesInConstraintsAndIndices) {
			EXPECT_NO_THROW(checkSource(R"(const string PREFIX = "a";
fn<int> read(int?[] a) {
    string text := PREFIX + "b";
    usize n { .constraint = ""::size..=(PREFIX + "b")::size } = 2;
    if (a[text::size] == null) return 0;
    return a["ab"::size];
})"));
			expectError(R"(fn f() { usize n { .constraint = 0..="ab"::size } = 3; })", Code::BindingConstraintViolation);
			expectError(R"(fn f() { string s = "ab"; usize n { .constraint = 0..=s::size } = 1; })", Code::InvalidBindingConstraint);
			expectError(R"(fn<int> f(int?[] a) { string s = "ab"; if (a[s::size] == null) return 0; return a[2]; })", Code::ReturnType);
		}

		TEST (SemanticValues, ResolvesExtentInitializerDependenciesBeforeReadingTheirSignatures) {
			expectError("fn a(int[N] x) {} const int N = z([2]); fn<int> z(int[SIZE] x) = x[0]; const usize SIZE = 1;", Code::InvalidConstant);
			expectError("fn a(int[N] x) {} const usize N = int[M]::size; const usize M = N;", Code::ConstantCycle);
			expectError("fn<int> z(int[N] xs) = xs[0]; const int N = z([2]);", Code::ConstantCycle);
			expectError("const Box<int[N]> BAD = 0; const int N = 2; typedef<struct> Box<T> { T x; }", Code::InvalidConstant);
		}

		TEST (SemanticValues, RecognizesPureMetadataInConstraintsAndConstantIndices) {
			EXPECT_NO_THROW(checkSource(R"(typedef<struct> Item { pub int n; }
fn<int> read(int?[] a) {
    usize n { .constraint = Item::type::rank..(2 ** 3) } = 7;
    if (a[Item::type::rank] == null) return 0;
    return a[2 ** 0 - 1];
})"));
			const std::string source = "fn<int[0]> source() = []; ";
			expectError(source + "fn<int> f(int?[] a) { if (a[source()::type::extent] == null) return 0; return a[0]; }", Code::ReturnType);
			expectError(source + "fn f() { usize n { .constraint = source()::type::extent..3 } = 2; }", Code::InvalidBindingConstraint);
			expectError(source + "const bool FIXED = source()::type::hasextent;", Code::InvalidConstant);
			expectError(source + "const bool SAME = source()::type == int[0]::type;", Code::InvalidConstant);
		}

		TEST (SemanticValues, LabelsTheOversizedExtentInANestedArray) {
			const auto check = [] (const std::string &source, unsigned bits, const char *span) {
				SCOPED_TRACE(source);
				try {
					checkSource(source, { .sizeBits = bits });
					FAIL() << "Expected an oversized array extent";
				} catch (const cde::ClothDiagnostic &error) {
					EXPECT_EQ(error.getCode(), Code::InvalidArray);
					ASSERT_EQ(error.getSourceLabels().size(), 1u);
					EXPECT_EQ(error.getSourceLabels().front().span.toString(), span);
				}
			};
			check("fn read(int[3]?[4294967296] matrix) {}", 32, "1:17-1:27");
			check("fn read(int[18446744073709551616]?[2] matrix) {}", 64, "1:13-1:33");
		}

		TEST (SemanticValues, ArrayBindingsKeepInnerExtentsAndSeparateCountsFromDeclaredTypes) {
			const CheckedProgram program = checkSource(R"(fn run() {
    int[][] rows = [[1, 2]];
    rows = [[3, 4], [5, 6]];
    def copy = rows;
}
fn<int[2][3]> matrix() = [[1, 2, 3], [4, 5, 6]];)");
			bool                 b_found = false;
			for (const decltype(program.arrayConstraints)::value_type &entry : program.arrayConstraints)
				if (entry.first->getLexeme() == "rows") {
					b_found = true;
					EXPECT_EQ(entry.second.spelling(), "int[][2]");
					EXPECT_EQ(program.localTypes.at(entry.first).spelling(), "int[][]");
				}
			ASSERT_TRUE(b_found);
			EXPECT_EQ(returned(program, "matrix").types.front().element().spelling(), "int[3]");
			expectError("fn run() { int[][] a = [[1,2]]; a = [[3]]; }", Code::InvalidArray);
			expectError("fn run() { int[][] a = [[1,2]]; a[0] = [3]; }", Code::InvalidArray);
			expectError("fn run() { int[][] a = [[1,2],[3]]; }", Code::InvalidArray);
			expectError("fn run() { int[][] a = [[1,2]]; int[][] b = a; b = [[3]]; }", Code::InvalidArray);
			EXPECT_NO_THROW(checkSource("fn<int[][]> make() = [[1,2]];\nfn run() { def a = make(); a = [[3]]; }"));
		}

		TEST (SemanticValues, ArrayMutationsUseTheRetainedElementShape) {
			const CheckedProgram cp_program   = checkSource(R"(fn<int[]> pop(int[][] rows) {
    rows.append([1,2]); rows.insert(0,[3,4]); rows.reserve(8);
    def row = rows.removeAt(1); rows.clear();
    return row;
})");
			std::size_t          st_mutations = 0;
			for (const decltype(cp_program.expressions)::value_type &entry : cp_program.expressions)
				if (entry.second.arrayMutation) ++st_mutations;
			EXPECT_EQ(st_mutations, 5u);
			expectError("fn f() { int[][] rows = [[1,2]]; rows.clear(); rows.append([3]); }", Code::InvalidArray);
			expectError("fn f() { def fixed = [1]; fixed.append(2); }", Code::InvalidArrayMutation);
			expectError("fn f(int[][] rows) { rows[0].clear(); }", Code::InvalidArrayMutation);
		}

		TEST (SemanticValues, ProviderAndRangeSelectionsSurviveChecking) {
			const CheckedProgram program = checkSource(R"(fn<usize> value() = int[2][3]?::size;
fn<float<16>> high() = float<16>?::max;
fn<Range<float<16>>> limits(float<16> high) = 1.0 ..= high;
fn<bool> member(int<8> n) = (1 .. 3) == n;
fn<typeinfo> element() = int[2]::type::element;
fn run() { for (float n <- 0.0 .. 1.0) {} }
)", {}, STANDARD_LIBRARY);
			EXPECT_EQ(program.providers.at(&returnedExpression(program, "value")).kind, ProviderKind::ArraySize);
			EXPECT_EQ(std::get<IntegerConstant>(returned(program).numericConstant), (IntegerConstant{ { 2 } }));
			EXPECT_EQ(std::get<double>(returned(program, "high").numericConstant), 65504.);
			EXPECT_EQ(returned(program, "limits").range, RangeOperation::Construct);
			EXPECT_EQ(returned(program, "member").range, RangeOperation::Membership);
			EXPECT_EQ(returned(program, "element").representedType, ResolvedType(KInteger));
			EXPECT_EQ(program.iterations.at(&firstLoop(program, "run")).kind, IterationKind::Range);
			expectError("fn<usize> bad() = string::size;", Code::InvalidProviderReceiver);
			expectError("fn<usize> bad() = int[]::size;", Code::InvalidProviderReceiver);
			expectError("fn<int> bad(int? n) = n::max;", Code::NullablePayloadAccess);
			expectError("fn<typeinfo> bad() = int::type::element;", Code::InvalidMetadataAccess);
			expectError("fn<Range<float>> bad() = 1.0 .. (1.0 / 0.0);", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("fn<Range<float>> bad() = {0.0 / 0.0, 1.0, false};", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("fn<Range<float<16>>> bad() = {0.0, 256.0 * 256.0, true};", Code::InvalidRangeValue, STANDARD_LIBRARY);
			expectError("fn bad() { for (def n <- (0.0/0.0) .. 1.0) {} }", Code::InvalidForLoop, STANDARD_LIBRARY);
			expectError("fn bad(int[] values) { for (float n <- values) {} }", Code::InvalidForLoop);
			expectError("fn bad(int[] values) { for (void n <- values) {} }", Code::InvalidForLoop);
		}

		TEST (SemanticValues, ProviderDefaultsUseOnlyValuesAlreadyInScope) {
			const CheckedProgram cp_program = checkSource(R"(typedef<struct> Point { int x; }
fn<typeinfo> current(typeinfo Point ?: Point::type) = Point;
fn<typeinfo> later(typeinfo d ?: Point::type, int Point) = d;
fn<typeinfo> earlier(int Point, typeinfo d ?: Point::type) = d;
)");
			const SymbolScope   &ss_globals = cp_program.units.front()->getGlobals();
			for (const std::string s_name : { "current", "later", "earlier" }) {
				SCOPED_TRACE(s_name);
				const CallableSignature &cs_function = *std::get<const CallableSignature *>(ss_globals.at(s_name).front().declaration);
				const Expression        *source      = cs_function.parameters.at(s_name == "earlier" ? 1 : 0).defaultValue.get();
				const ExpressionInfo    &ei_info     = cp_program.expressions.at(source);
				EXPECT_EQ(cp_program.providers.at(source).typeReceiver, s_name != "earlier");
				ASSERT_TRUE(ei_info.representedType);
				if (s_name == "earlier")
					EXPECT_EQ(ei_info.representedType, ResolvedType(KInteger));
				else
					EXPECT_EQ(ei_info.representedType->declaration, &ss_globals.at("Point").front());
			}
			expectError("typedef<class> Point {}\nfn f(int Point ?: Point) {}", Code::InvalidParameterDefault);
			expectError("typedef<class> Point {}\nfn f(int d ?: Point, int Point) {}", Code::InvalidParameterDefault);
		}

		TEST (SemanticValues, QualifiedMetadataUsesAnAvailableValueBeforeANestedType) {
			const CheckedProgram  cp_program = checkSource(R"(typedef<class> Outer { pub typedef<class> Leaf {} }
typedef<struct> Fields { pub int Leaf; }
fn<typeinfo> nested() = Outer.Leaf::type;
fn<typeinfo> shadow(Fields Outer) = Outer.Leaf::type;
)");
			const ExpressionInfo &ei_nested  = returned(cp_program, "nested");
			const ExpressionInfo &ei_shadow  = returned(cp_program, "shadow");
			ASSERT_TRUE(ei_nested.representedType);
			const Symbol &sym_outer = cp_program.units.front()->getGlobals().at("Outer").front();
			EXPECT_EQ(ei_nested.representedType->declaration, &sym_outer.members.at("Leaf").front());
			EXPECT_EQ(ei_shadow.representedType, ResolvedType(KInteger));
			EXPECT_TRUE(cp_program.providers.at(&returnedExpression(cp_program, "nested")).typeReceiver);
			EXPECT_FALSE(cp_program.providers.at(&returnedExpression(cp_program, "shadow")).typeReceiver);
			expectError("typedef<class> Outer { pub typedef<class> Leaf {} }\nfn f(int Outer) { Outer.Leaf::type; }", Code::InvalidStructField);
			expectError("typedef<class> Outer {}\nfn f(Outer value) { value.missing::type; }", Code::InvalidClassMember);
			expectError("typedef<enum> E { A; }\nfn f() { E.missing::type; }", Code::InvalidEnumMember);
		}

		TEST (SemanticValues, NamedArrayReceiversKeepQualifiedLookupAndExtentDiagnostics) {
			const CheckedProgram program = checkSource(R"(typedef<class> Outer { pub typedef<struct> Row {} }
typedef<struct> Fields { pub int[3][4] Row; }
fn<typeinfo> nested() = Outer.Row[2][3]::type::element;
fn<typeinfo> shadow(Fields Outer) = Outer.Row[2]::type;
)");
			const auto          &nested  = returned(program, "nested").representedType;
			const auto          &shadow  = returned(program, "shadow").representedType;
			if (!nested || !shadow) {
				FAIL() << "Expected type metadata for both qualified receivers";
			}
			EXPECT_EQ(nested->arrayExtent(), 3u);
			EXPECT_EQ(nested->element().declaration, &program.units.front()->getGlobals().at("Outer").front().members.at("Row").front());
			EXPECT_EQ(shadow->spelling(), "int[4]");

			const std::string row = "typedef<struct> Row {}\n";
			expectError(row + "fn f(int Row) { Row[2]::type; }", Code::InvalidIndex);
			expectError(row + "fn f() { Row[18446744073709551616]::type; }", Code::InvalidArray);
		}

		TEST (SemanticValues, TopLevelStateQualifiesTheSameTypeInSignaturesMetadataAndTests) {
			const CheckedProgram   cp_program = checkSource(R"(fn<Ready.Data> echo(Ready.Data data) = data;
fn<typeinfo> metadata() = Ready.Data::type;
fn<bool> matches(Object value) = value is Ready.Data;
fn<typeinfo> shadow(Fields Ready) = Ready.Data::type;
fn<bool> compare(Choice choice, Fields Ready) = choice is Ready.Data;
pub typedef<class> Host { default state Ready; }
pub typedef<state<void>> Ready for Host { pub typedef<struct> Data {} }
typedef<class> Choice { pub operator is(Choice other) = true; }
typedef<struct> Fields { pub Choice Data; })");
			const SymbolScope     &ss_globals = cp_program.units.front()->getGlobals();
			const Symbol          &sym_data   = ss_globals.at("Ready").front().members.at("Data").front();
			const DeclarationInfo &di_echo    = cp_program.declarations.at(&ss_globals.at("echo").front());
			ASSERT_EQ(di_echo.parameters.size(), 1u);
			EXPECT_EQ(di_echo.parameters.front().declaration, &sym_data);
			EXPECT_EQ(di_echo.returns, di_echo.parameters);
			const ExpressionInfo &ei_metadata = returned(cp_program, "metadata"), &ei_shadow = returned(cp_program, "shadow");
			EXPECT_EQ(ei_metadata.representedType, di_echo.parameters.front());
			EXPECT_EQ(returned(cp_program, "matches").testedType, di_echo.parameters.front());
			EXPECT_TRUE(cp_program.providers.at(&returnedExpression(cp_program, "metadata")).typeReceiver);
			ASSERT_TRUE(ei_shadow.representedType);
			EXPECT_EQ(ei_shadow.representedType->declaration, &ss_globals.at("Choice").front());
			EXPECT_FALSE(cp_program.providers.at(&returnedExpression(cp_program, "shadow")).typeReceiver);
			EXPECT_EQ(returned(cp_program, "compare").argumentContract, &ss_globals.at("Choice").front().members.at(std::string(toString(KIs))).front());
		}

		TEST (SemanticValues, StateTypePathsRespectLexicalVisibilityAndNominalTypePrecedence) {
			const std::string s_state = R"(pub typedef<class> Host { default state Ready; }
pub typedef<state<void>> Ready for Host {
    typedef<class> Hidden { pub typedef<struct> Leaf {} }
    pub typedef<struct> Data {}
    mt<Hidden.Leaf> keep(Hidden.Leaf value) = value;
}
)";
			expectError(s_state + "fn<typeinfo> f() = Ready.Hidden.Leaf::type;", Code::PrivateNestedType);
			expectError(s_state + "fn f(Ready stateValue) {}", Code::UnsupportedType);
			expectError(s_state + "fn f(Host.Ready.Data value) {}", Code::UnsupportedType);
			const CheckedProgram cp_program =
			    checkSource(s_state + "typedef<class> Ready { pub typedef<class> Data {} }\nfn<typeinfo> f() = Ready.Data::type;");
			const std::vector<Symbol> &v_names = cp_program.units.front()->getGlobals().at("Ready");
			const auto                 it_type = std::ranges::find(v_names, SymbolKind::Type, &Symbol::kind);
			ASSERT_NE(it_type, v_names.end());
			const std::optional<ResolvedType> &opt_data = returned(cp_program, "f").representedType;
			ASSERT_TRUE(opt_data);
			EXPECT_EQ(opt_data->declaration, &it_type->members.at("Data").front());
		}

		TEST (SemanticValues, TypeTestsRequireAValueTypeAsTheTarget) {
			expectError("fn<bool> f(int? value) = value is void;", Code::VoidType);
			expectError("fn<bool> f<T>(T value) = value is void;", Code::VoidType);
			expectError("fn f() { (if (true) { return; } else { return; }) is void; }", Code::VoidType);
			expectError("fn<bool> f() = 1 is void?;", Code::InvalidNullableType);
			expectError("fn noop() {} fn<bool> f() = noop() is int;", Code::VoidValue);
			EXPECT_NO_THROW(checkSource("fn<void> discard(int value) { value -> void; } fn<bool> f() = void::type is typeinfo;"));
		}

		TEST (SemanticValues, MetadataValidatesKnownTypesAndPreservesSymbolicArrayElements) {
			for (unsigned const u_bits : { 32u, 64u }) {
				const CheckedProgram cp_program = checkSource(R"(fn<typeinfo> value() = void::type;
fn<usize> rank() = void::type::rank;
fn<string> name() = void::type::str;
fn<typeinfo> element<T>(T sample) = T[]::type::element;
fn<usize> inspect(typeinfo descriptor) = descriptor::width;
)",
				                                              { .sizeBits = u_bits });
				EXPECT_EQ(returned(cp_program).representedType, ResolvedType(KVoid));
				EXPECT_EQ(returned(cp_program, "rank").types, ResultTypes{ ResolvedType(KUsize) });
				const Symbol                      &sym_element     = cp_program.units.front()->getGlobals().at("element").front();
				const std::optional<ResolvedType> &opt_represented = returned(cp_program, "element").representedType;
				ASSERT_TRUE(opt_represented);
				EXPECT_EQ(*opt_represented, cp_program.declarations.at(&sym_element).parameters.front());
			}
			expectError("fn f() { void?::type; }", Code::InvalidNullableType);
			expectError("fn f() { null::type; }", Code::ExplicitNullableType);
			expectError("fn f<T>() { T::type::width; }", Code::InvalidMetadataAccess);
			const std::string s_overloads = "fn pick(string s) {}\nfn pick(char ch) {}\n";
			expectError(s_overloads + "fn f() { pick((bool::type -> typeinfo)::width); }", Code::InvalidMetadataAccess);
			expectError(s_overloads + "fn f() { def d = bool::type; pick(d::width); }", Code::NoMatchingCall);
			expectError("fn pick(bool b) {}\nfn f() { def d = bool::type; pick(d::width); }", Code::InvalidMetadataAccess);
		}

		TEST (SemanticValues, MetadataTracksContinuingPathsAndDeferredReads) {
			expectError("fn f() { (null ?: bool::type)::width; }", Code::InvalidMetadataAccess);
			expectError("fn f() { def d := bool::type; usize read = { return d::width; }; }", Code::InvalidMetadataAccess);
			expectError("fn f() { def d = bool::type; do { d::width; } while (false); }", Code::InvalidMetadataAccess);
			EXPECT_NO_THROW(checkSource(R"(typedef<class> Holder { pub def<typeinfo> d = bool::type; }
fn guarded(Holder? h) { (h?.d::type ?: typeinfo::type)::width; }
fn deferred() { def d = bool::type; usize read = { return d::width; }; read; d::width; }
fn repeat(bool flag) { def d = bool::type; do { d::width; } while (flag); }
fn iterate() { def d = bool::type; for (def i <- [1, 2]) { d::width; } d::width; }
)"));
		}

		TEST (SemanticValues, MetadataFlowsThroughBindingsAndContinuingBranches) {
			expectError("fn<typeinfo> bad() { def d = int::type; return d::element; }", Code::InvalidMetadataAccess);
			expectError("fn<typeinfo> bad(bool flag) { def d = int[1]::type; d = if (flag) { int::type; } else { int::type; }; return d::element; }",
			            Code::InvalidMetadataAccess);
			const CheckedProgram program =
			    checkSource("fn<typeinfo> value(bool flag) { def d = int::type; if (flag) { d = int[1]::type; } return d::element; }");
			bool b_runtime = false;
			for (const auto &[node, selection] : program.providers) {
				if (selection.metadata == MetadataQuery::Element) {
					b_runtime = true;
					EXPECT_FALSE(program.expressions.at(node).representedType);
				}
			}
			EXPECT_TRUE(b_runtime);
			expectError("fn<string> bad(typeinfo? info) = info::str;", Code::NullablePayloadAccess);
		}

		TEST (SemanticValues, InterpolationRetainsTheSelectedFormatter) {
			const CheckedProgram program = checkSource(R"(typedef<class> Text<T> { operator ::str() -> string = "text"; }
fn<string> value(Text<int>? item) = #"{item}";)");
			ASSERT_EQ(program.textConversions.size(), 1u);
			const ProviderSelection &ps_format = program.textConversions.begin()->second;
			ASSERT_TRUE(ps_format.formatter);
			EXPECT_TRUE(ps_format.receiver.nullable());
			EXPECT_NE(ps_format.formatterInstance, nullptr);
			expectError(R"(typedef<struct> S {}
fn<string> value(S s) = #"{s}";)",
			            Code::UnsupportedInterpolationType);
		}

		TEST (SemanticValues, ReadOnlyDefaultsRejectUserFormattersAtTheReceiver) {
			const std::string s_types = R"(typedef<class> Item { pub operator ::str() = "item"; }
typedef<class> Holder(pub def<Item> item) {}
)";
			try {
				checkSource(s_types + "fn format(Holder h,\n    string label ?: h.item::str) {}");
				FAIL() << "Expected a read-only formatter diagnostic";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::InvalidParameterDefault) << error.what();
				const std::vector<cde::SourceLabel> &v_labels = error.getSourceLabels();
				ASSERT_EQ(v_labels.size(), 2u);
				EXPECT_EQ(v_labels[0].span.toString(), "4:21-4:27");
				EXPECT_EQ(v_labels[1].span.toString(), "4:12-4:17");
			}
			expectError(s_types + "fn format(Item?[] items, string s ?: items::str) {}", Code::InvalidParameterDefault);
			expectError(s_types + "fn format(Holder? h, string? s ?: h?.item::str) {}", Code::InvalidParameterDefault);
			expectError(s_types + "fn format(Item? item, string s ?: item::str) {}", Code::NullablePayloadAccess);
			expectError(R"(typedef<struct> Item { pub operator ::str() = "item"; }
fn format(Item item, string s ?: item::str) {})",
			            Code::InvalidParameterDefault);
			EXPECT_NO_THROW(checkSource(s_types + R"(fn format(Item item, string s ?: item::type::str) {}
fn<Item> copy(Item item) = item;
fn temporary(Item item, string s ?: copy(item)::str) {})"));
		}

		TEST (SemanticValues, ReadOnlyFormattingUsesKnownClassApplications) {
			const std::string        s_program  = R"(typedef<interface> View<T> {}
typedef<class> Text<T> : View<T> { pub operator ::str() = "text"; }
fn format(View<int> item, string direct ?: item::str, string interpolated ?: #"{item}") {}
)";
			const CheckedProgram     cp_program = checkSource(s_program + "fn other(Text<bool> text) {}");
			const CallableSignature &cs_format  = *std::get<const CallableSignature *>(cp_program.units.front()->getGlobals().at("format").front().declaration);
			const ProviderSelection &direct     = cp_program.providers.at(cs_format.parameters[1].defaultValue.get());
			EXPECT_EQ(direct.kind, ProviderKind::Format);
			EXPECT_FALSE(direct.callsFormatter);
			ASSERT_EQ(cp_program.textConversions.size(), 1u);
			EXPECT_FALSE(cp_program.textConversions.begin()->second.callsFormatter);
			EXPECT_FALSE(cp_program.defaultEffects.at(&cs_format.parameters[1]).mayCallOrMutate);
			EXPECT_FALSE(cp_program.defaultEffects.at(&cs_format.parameters[2]).mayCallOrMutate);
			expectError(s_program + "fn materialize<T>(T value) { Text<T>? text = null; }\nfn start() { materialize(1); }", Code::InvalidParameterDefault);
		}

		TEST (SemanticValues, ReadOnlyFormattersRequireAClassSatisfyingEveryBound) {
			const std::string s_program = R"(typedef<interface> Tagged {}
typedef<class> Base(int id) { pub Base() : (0) {}
    pub operator ::str() = "base"; }
fn format<T: Base & Tagged>(T item, string s ?: item::str) {}
)";
			EXPECT_NO_THROW(checkSource(s_program + "typedef<class> Other : Tagged {}"));
			expectError(s_program + "typedef<class> Both : Base, Tagged {}", Code::InvalidParameterDefault);
		}

		TEST (SemanticValues, ReportsAnEarlierFormatterBeforeAnotherErrorInTheSameDefault) {
			const std::string s_program = R"(typedef<interface> View<T> {}
typedef<class> Text<T> : View<T> { pub operator ::str() = "text"; }
fn format(View<int> item, int n ?: if (true) { item::str; false + 1; } else { 0; }) {}
)";
			expectError(s_program, Code::BinaryOperands);
			expectError(s_program + "fn later<T>() { Text<int>? text = null; }", Code::InvalidParameterDefault);
		}

		TEST (SemanticValues, IterationRetainsTheLibrarySnapshotAndSlotDeclarations) {
			const std::filesystem::path p_root = std::filesystem::path(__FILE__).parent_path().parent_path() / "Inputs/collection";
			Lexer                       l_lexer{ SourceFile(p_root / "main.co") };
			const CheckedProgram        cp_program(SymbolTable(Parser(l_lexer).parse()), {}, p_root / "standard");
			const Iteration            &it_plan = cp_program.iterations.at(&firstLoop(cp_program, "run"));
			EXPECT_EQ(it_plan.kind, IterationKind::Snapshot);
			EXPECT_EQ(it_plan.element, ResolvedType(KInteger));
			ASSERT_TRUE(it_plan.snapshot);
			ASSERT_NE(it_plan.snapshot->instance, nullptr);
			EXPECT_EQ(it_plan.snapshot->symbol->name.getOperator(), OForeach);
			ASSERT_NE(it_plan.slots, nullptr);
			EXPECT_EQ(it_plan.slots->visibility, Visibility::Private);
			EXPECT_EQ(it_plan.slots->name.getLexeme(), "slots");
			ASSERT_NE(it_plan.slotValue, nullptr);
			EXPECT_EQ(it_plan.slotValue->name.getLexeme(), "value");
		}

		TEST (SemanticValues, PrivateValidatorsFollowTheSelectedDeclaringSetter) {
			const std::string    base      = R"(typedef<class> Base<T>(int seed) {
    pub Base() : (0) {}
    operator []?(usize i) = true;
    pub operator []=(usize i, T value) {}
}
typedef<class> Child : Base<int> { operator []?(usize i) = false; }
)";
			const CheckedProgram program   = checkSource(base + "fn write(Child child) { child[0] = 17; }");
			const Symbol        &validator = program.units.front()->getGlobals().at("Base").front().members.at(std::string(toString(OIndexValidate))).front();
			ASSERT_EQ(program.writes.size(), 1u);
			const ExpressionInfo &write = program.writes.begin()->second;
			ASSERT_TRUE(write.indexed);
			EXPECT_EQ(write.indexed->operation, write.symbol);
			EXPECT_EQ(write.indexed->validator, &validator);
			EXPECT_NE(write.indexed->validatorInstance, nullptr);
			expectError(base + "fn bad(Child child) { child[0]++; }", Code::InvalidIndex);
			expectError("typedef<class> C { operator []?(int i) = true;\npub operator []=(usize i, int v) {} }", Code::InvalidOperatorDeclaration);
			expectError(R"(typedef<class> Parent(int seed) {
    pub Parent() : (0) {}
    operator []?(usize i) = true;
    pub operator []=(usize i, int value) {}
}
typedef<class> C : Parent {
    operator []?(usize i) = false;
    pub operator [](usize i) = 3;
}
fn bad(C c) { c[0] += 1; })",
			            Code::InvalidIndex);
			expectError("typedef<class> C { def<int> n = 0;\noperator []?(int i) -> bool { n++; return true; } }", Code::InvalidOperatorDeclaration);
			expectError("typedef<struct> Snapshot<T> { T[] slots; }\ntypedef<class> Fake { pub operator foreach() -> Snapshot<int> = { [] }; }",
			            Code::InvalidOperatorDeclaration);
		}
	}
}
