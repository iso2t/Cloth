// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ast/expr/expressions.hpp>
#include <ast/stmt/statements.hpp>
#include <semantic/resolved_type.hpp>

#include "ast/decl/declarations.hpp"
#include "ast/expr/expression.hpp"
#include "cde/cloth_diagnostic.hpp"
#include "cde/diagnostic_code.hpp"
#include "checked_program_test.hpp"
#include "gtest/gtest.h"
#include "lexer/lexer.hpp"
#include "semantic/checked_program.hpp"
#include "semantic/symbol_table.hpp"
#include "token/token.hpp"

namespace cloth::test {
	namespace {

		const ExpressionInfo &callIn (const CheckedProgram &program, std::string_view name) {
			return program.expressions.at(&bodyExpression(program.units.front()->getGlobals().at(std::string(name)).front()));
		}

		TEST (SemanticGenerics, InternsCallsAndKeepsEachBodyAndItsBindings) {
			const CheckedProgram     cp_program   = checkSource(R"(fn<T> identity<T>(T item) = item;
fn<int> first() = identity<int>(1);
fn<int> again() = identity<int<32>>(2);
fn<bool> another() = identity(true);
)");
			const Symbol            &sym_identity = cp_program.units.front()->getGlobals().at("identity").front();
			const CallableSignature &cs_identity  = *std::get<const CallableSignature *>(sym_identity.declaration);
			const Expression        &e_read       = bodyExpression(sym_identity);
			const Token             &t_item       = cs_identity.parameters.front().name;
			const GenericInstance   *gi_int = callIn(cp_program, "first").instance, *gi_bool = callIn(cp_program, "another").instance;
			ASSERT_NE(gi_int, nullptr);
			ASSERT_NE(gi_bool, nullptr);
			EXPECT_EQ(gi_int, callIn(cp_program, "again").instance);
			EXPECT_EQ(gi_int, callIn(cp_program, "first").contractInstance);
			EXPECT_NE(gi_int, gi_bool);
			EXPECT_EQ(cp_program.instances.size(), 2u);
			EXPECT_EQ(gi_int, &cp_program.instances.at({ &sym_identity, std::nullopt, { ResolvedType(KInteger) } }));
			EXPECT_EQ(gi_int->body.expressions.at(&e_read).types, ResultTypes{ ResolvedType(KInteger) });
			EXPECT_EQ(gi_bool->body.expressions.at(&e_read).types, ResultTypes{ ResolvedType(KBoolean) });
			EXPECT_EQ(gi_int->body.localTypes.at(&t_item), ResolvedType(KInteger));
			EXPECT_EQ(gi_bool->body.localTypes.at(&t_item), ResolvedType(KBoolean));
			EXPECT_EQ(gi_bool->body.references.at(&dynamic_cast<const NameExpression &>(e_read).name), &t_item);
			EXPECT_EQ(cp_program.expressions.at(&e_read).types.front().parameter, cp_program.declarations.at(&sym_identity).parameters.front().parameter);
			EXPECT_NE(cp_program.localTypes.at(&t_item).parameter, nullptr);
		}

		TEST (SemanticGenerics, ResolvesOptAsAnOrdinaryTypeName) {
			EXPECT_NO_THROW(checkSource("typedef<struct> opt<T> { T value; }\nfn use(opt<opt<int>> value) {}"));
			expectError("fn use(opt<int> value ?: 7) {}", cde::DiagnosticCode::UnsupportedType);
		}

		TEST (SemanticGenerics, KeepsProviderReceiversInTheSelectedBody) {
			const CheckedProgram   program  = checkSource(R"(fn<typeinfo> describe<T>(T value) = value::type;
fn<typeinfo> integer() = describe(42);
fn<typeinfo> boolean() = describe(true);)");
			const Symbol          &function = program.units.front()->getGlobals().at("describe").front();
			const Expression      &provider = bodyExpression(function);
			const GenericInstance *integer = callIn(program, "integer").instance, *boolean = callIn(program, "boolean").instance;
			ASSERT_NE(integer, nullptr);
			ASSERT_NE(boolean, nullptr);
			EXPECT_EQ(integer->body.providers.at(&provider).receiver, ResolvedType(KInteger));
			EXPECT_EQ(boolean->body.providers.at(&provider).receiver, ResolvedType(KBoolean));
			EXPECT_NE(program.providers.at(&provider).receiver.parameter, nullptr);
		}

		TEST (SemanticGenerics, RejectedOverloadLeavesOnlyTheWinningNestedCallAndProvider) {
			const std::string narrow = "fn<int> pick(int<8>? value, int<8> limit) = 1;\n";
			const std::string wide   = "fn<int> pick(int<64>? value, int<64> limit) = 2;\n";
			ResolvedType      wideInteger(KInteger);
			wideInteger.width = 64;
			for (const bool narrowFirst : { true, false }) {
				SCOPED_TRACE(narrowFirst);
				// The first argument can specialize for either overload. The second rules out int<8>.
				const CheckedProgram  program  = checkSource((narrowFirst ? narrow + wide : wide + narrow) + R"(
fn<T?> make<T>(typeinfo info ?: T::type) = null;
fn<int> run() = pick(make(), 1000);
)");
				const SymbolScope    &globals  = program.units.front()->getGlobals();
				const Symbol         &winner   = globals.at("pick").at(narrowFirst ? 1 : 0);
				const auto           &call     = dynamic_cast<const CallExpression &>(bodyExpression(globals.at("run").front()));
				const ExpressionInfo &selected = program.expressions.at(&call);
				EXPECT_EQ(selected.symbol, &winner);
				EXPECT_EQ(selected.argumentContract, &winner);

				const Symbol &make = globals.at("make").front();
				ASSERT_EQ(program.instances.size(), 1u);
				const GenericInstance &instance = program.instances.at({ .declaration = &make, .receiver = std::nullopt, .arguments = { wideInteger } });
				const ExpressionInfo  &nested   = program.expressions.at(call.suppliedArguments.front().expression.get());
				EXPECT_EQ(nested.instance, &instance);
				const auto              *signature = std::get<const CallableSignature *>(make.declaration);
				const ProviderSelection &provider  = instance.body.providers.at(signature->parameters.front().defaultValue.get());
				EXPECT_EQ(provider.kind, ProviderKind::Type);
				EXPECT_EQ(provider.receiver, wideInteger);
			}
		}

		TEST (SemanticGenerics, KeepsOrderedArgumentsAndOnlyInstantiatesWinningOverloads) {
			const CheckedProgram cp_program = checkSource(R"(fn<A> choose<A, B>(A first, B second) = first;
fn<int> pick(int item) = item;
fn<T> pick<T>(T item) = item;
fn<int> forward() = choose(1, true);
fn<bool> swapped() = choose(true, 1);
fn<int> ordinary() = pick(1);
)");
			const Symbol        &sym_choose = cp_program.units.front()->getGlobals().at("choose").front();
			EXPECT_EQ(callIn(cp_program, "forward").instance,
			          &cp_program.instances.at({ &sym_choose, std::nullopt, { ResolvedType(KInteger), ResolvedType(KBoolean) } }));
			EXPECT_EQ(callIn(cp_program, "swapped").instance,
			          &cp_program.instances.at({ &sym_choose, std::nullopt, { ResolvedType(KBoolean), ResolvedType(KInteger) } }));
			EXPECT_EQ(callIn(cp_program, "ordinary").instance, nullptr);
			EXPECT_EQ(cp_program.instances.size(), 2u);
		}

		TEST (SemanticGenerics, ResolvesClosedMethodTemplatesAtTheCall) {
			const std::string s_box = R"(typedef<class> Box<T> {
    pub mt<U> read<U>(T value, U other) = other;
    pub mt<U> read<U>(int value, U other) = other;
}
)";
			EXPECT_NO_THROW(checkSource(s_box + "fn use(Box<int> b) {}"));
			expectError(s_box + "fn use(Box<int> b) { b.read<bool>(1, true); }", cde::DiagnosticCode::AmbiguousCall);
			expectError(s_box + "fn use(Box<int> b) { b.read(1, true); }", cde::DiagnosticCode::AmbiguousCall);
			const CheckedProgram cp_program = checkSource(s_box + "fn<bool> use(Box<bool> b) = b.read(1, true);");
			const Symbol        &sym_method = cp_program.units.front()->getGlobals().at("Box").front().members.at("read").back();
			EXPECT_EQ(callIn(cp_program, "use").argumentContract, &sym_method);
			expectError("typedef<class> Box<T> { mt read<U>(T v, U u) {}\n mt read<V>(T v, V u) {} }", cde::DiagnosticCode::DuplicateMethod);
			expectError("typedef<class> Box<T> { mt read(T v) {}\n mt read(int v) {} }\nfn use(Box<int> b) {}", cde::DiagnosticCode::DuplicateMethod);
			const std::string s_virtual = R"(typedef<class> Entity<A>(bool tag) {
    pub Entity() : (false) {}
    pub virtual mt<T> echo<T>(A key, T value) = value;
    pub virtual mt<T> echo<T>(int key, T value) = value;
}
)";
			EXPECT_NO_THROW(checkSource(s_virtual + "fn use(Entity<int> e) {}"));
			expectError(s_virtual + "typedef<class> Player : Entity<int> { pub override mt<U> echo<U>(int key, U value) = value; }",
			            cde::DiagnosticCode::InvalidVirtualMethod);
		}

		TEST (SemanticGenerics, ChecksInterfaceAndStateContractsWhenTheirOwnerCloses) {
			const std::string s_interface = R"(typedef<interface> View<T> {
    pub mt<U> read<U>(T value, U other);
    pub mt<U> read<U>(int value, U other);
}
)";
			EXPECT_NO_THROW(checkSource(s_interface + "fn<bool> read(View<bool> v) = v.read(1, true);"));
			expectError(s_interface + "fn use(View<int> v) {}", cde::DiagnosticCode::DuplicateMethod);
			expectError(s_interface + "fn use(View<int> v) { v.read(1, true); }", cde::DiagnosticCode::DuplicateMethod);
			const std::string s_state = R"(typedef<class> Host<T> {
    pub state<int> ::echo<U>(T left, U right);
    pub state<int> ::echo<U>(int head, U other);
    pub default state<void> Ready { mt<int> echo<V>(T x, V y) = 1; }
}
)";
			EXPECT_NO_THROW(checkSource(s_state + "fn<int> use(Host<bool> h) = h::echo(true, true);"));
			expectError(s_state + "fn use(Host<int> h) {}", cde::DiagnosticCode::InvalidStateContract);
			expectError(s_state + "fn use(Host<int> h) { h::echo(1, true); }", cde::DiagnosticCode::InvalidStateContract);
		}

		TEST (SemanticGenerics, ValidatesTheOpenReceiverBoundAfterReselectingAnOverload) {
			const std::string s_types = R"(typedef<class> Base(pub def<bool> tag) {
    pub Base() : (false) {}
    pub mt<int> read() = 1;
}
typedef<class> Player : Base {}
typedef<class> Other {
    pub mt<int> read() = 2;
    pub operator ==(Object other) = false;
}
typedef<class> Holder<T: Base>(def<T> value, def<Other> other) {
    mt<T> get(Object arg) = value;
    mt<Other> get(Player arg) = other;
)";
			const std::string s_use   = ";\n}\nfn use(Holder<Player> holder) {}";
			for (const char *s_member : { "mt<int> test() = get(value).read()", "mt<bool> test() = get(value).tag", "mt<bool> test() = get(value) == value" })
				expectError(s_types + s_member + s_use, cde::DiagnosticCode::InvalidClassMember);
			EXPECT_NO_THROW(checkSource(s_types + "mt<Object> test() = get(value)" + s_use));
		}

		TEST (SemanticGenerics, InfersExactTypesBeforeContextualizingLiterals) {
			const CheckedProgram   cp_program = checkSource(R"(fn<T> pick<T>(T a, T b) = a;
fn<T> first<T>(T[] data, T sample) = sample;
fn<int<8>> left(int<8> n) = pick(1, n);
fn<int<8>> right(int<8> n) = pick(n, 1);
fn<int<8>> named(int<8> n) = pick(b=n, a=1+2);
fn<int<8>> array(int<8> n) = first([1, 2], n);
fn<int[]> growable(int[] xs, int n) = pick([n], xs);
fn<float<64>> floating(float<64> n) = pick(1.5, n);
)");
			const GenericInstance *gi_pick    = callIn(cp_program, "left").instance;
			ASSERT_NE(gi_pick, nullptr);
			EXPECT_EQ(gi_pick, callIn(cp_program, "right").instance);
			EXPECT_EQ(gi_pick, callIn(cp_program, "named").instance);
			EXPECT_EQ(gi_pick->signature.returns.front().width, 8u);
			EXPECT_EQ(callIn(cp_program, "array").types, gi_pick->signature.returns);
			EXPECT_EQ(callIn(cp_program, "growable").types.front().spelling(), "int[]");
			EXPECT_EQ(callIn(cp_program, "floating").types.front().width, 64u);
		}

		TEST (SemanticGenerics, SettlesOrdinaryOverloadsBeforeInferringGenericCandidates) {
			using Code                      = cde::DiagnosticCode;
			const CheckedProgram cp_program = checkSource(R"(typedef<class> Base(int seed) { pub Base() : (0) {} }
typedef<class> Child : Base {}
fn<string> pick(Base value) = "base";
fn<T> pick<T>(T value) = value;
fn<string> ordinary(Child item) = pick(item);
fn<int> generic() = pick(1);
typedef<class> Methods {
    pub mt<bool> test(int<8> value) = true;
    pub mt<T> test<T>(T value) = value;
}
fn<bool> method(Methods methods) = methods.test(1);
)");
			EXPECT_EQ(callIn(cp_program, "ordinary").instance, nullptr);
			EXPECT_NE(callIn(cp_program, "generic").instance, nullptr);
			EXPECT_EQ(callIn(cp_program, "method").instance, nullptr);
			expectError("fn pick(int<8> v) {}\nfn pick(int<64> v) {}\nfn pick<T>(T v) {}\nfn use() { pick(1); }", Code::AmbiguousCall);
			expectError("fn pick<T>(T a, int b) {}\nfn pick<T,U>(T a, U b) {}\nfn use() { pick(true,1); }", Code::AmbiguousCall);
		}

		TEST (SemanticGenerics, InfersUnresolvedTypeParametersFromExpectedResults) {
			using Code                   = cde::DiagnosticCode;
			const CheckedProgram program = checkSource(R"(
typedef<struct> Slot<T> { pub T value; }
typedef<struct> Pair<A,B> { pub A left, pub B right; }
fn<T?> empty<T>() = null;
fn<Slot<T>?> slot<T>() = null;
fn<Pair<T,T>?> repeated<T>() = null;
fn<T?, U?> pair<T, U>() = null, null;
fn<T> keep<T>(T value) = value;
fn<T?> signedValue<T: int<_>>() = null;
fn<T?> read<T>(string text) = null;
fn<T?> read<T>(int value) = null;
fn<T?> defaulted<T = int>() = null;
typedef<class> Reader { pub mt<T?> read<T>() = null; }
fn<int?> inferred() = empty();
fn<int?> written() = empty<int>();
fn<int?> placeholder() = empty<_>();
fn<Slot<int>?> nested() = slot();
fn<int?, string?> both() = pair();
fn assignBoth() { int? number = null; string? text = null; number, text = pair(); }
fn<int?> method(Reader reader) = reader.read();
fn<int?> local() { int? value = empty(); value = read("text"); return value; }
fn sink(int? value) {} fn sink(bool? value) {}
fn consume() { sink(signedValue()); }
fn onlyInt(int? value) {} fn overloaded() { onlyInt(read("text")); }
fn onlyText(string? value) {} fn nestedDefault() { onlyText(defaulted()); }
fn accept(Pair<int,bool>? value) {} fn accept(Pair<int,int>? value) {} fn consistent() { accept(repeated()); }
fn<string?> directDefault() = defaulted();
fn<bool> fromArgument() = keep(1);
fn<U?> forward<U: int<_>>() = signedValue();
)");
			EXPECT_EQ(callIn(program, "inferred").instance, callIn(program, "written").instance);
			EXPECT_EQ(callIn(program, "inferred").instance, callIn(program, "placeholder").instance);
			EXPECT_EQ(callIn(program, "fromArgument").types.front(), ResolvedType(KInteger));
			EXPECT_EQ(callIn(program, "method").types.front().spelling(), "int?");
			EXPECT_EQ(callIn(program, "nested").types.front().spelling(), "Slot<int>?");
			ASSERT_EQ(callIn(program, "both").types.size(), 2u);
			EXPECT_EQ(callIn(program, "both").types.back().spelling(), "string?");
			EXPECT_EQ(callIn(program, "directDefault").types.front().spelling(), "string?");
			expectError("fn<T?> read<T>() = null; fn use() { read(); }", Code::GenericInferenceFailed);
			expectError("fn<T> keep<T>(T value) = value; fn<string> use(int n) = keep(n);", Code::ReturnType);
			expectError("fn<T?> read<T>() = null; fn<string?> use() = read<int>();", Code::ReturnType);
			expectError("fn<T?> read<T>() = null; fn take(int? n) {} fn take(bool? b) {} fn use() { take(read()); }", Code::AmbiguousCall);
		}

		TEST (SemanticGenerics, NullableDestinationsInferThePayloadForPresentResults) {
			using Code                   = cde::DiagnosticCode;
			const CheckedProgram program = checkSource(R"(fn<T> signedValue<T: int<_>>() = 42;
fn<T> unsignedValue<T: unsigned int<_> = unsigned int>(T n ?: 42) = n;
fn<T, T?> pair<T: int<_>>() = 1, null;
fn<int<65>?> inferred() = signedValue();
fn<int<65>> written() = signedValue<int<65>>();
fn<U?> forward<U: int<_>>() = signedValue();
fn<unsigned int<12>?> placeholder() = unsignedValue<_>();
fn<unsigned int<12>?> literal() = unsignedValue(42);
fn<int<13>?, int<13>?> both() = pair();
fn take(unsigned int<8>? n) {}
fn consume() { take(unsignedValue()); }
fn assign() { int<16>? n = null; n = signedValue(); }
)");
			EXPECT_EQ(callIn(program, "inferred").instance, callIn(program, "written").instance);
			EXPECT_EQ(callIn(program, "inferred").types.front().spelling(), "int<65>");
			EXPECT_EQ(callIn(program, "placeholder").instance, callIn(program, "literal").instance);
			EXPECT_EQ(callIn(program, "placeholder").types.front().spelling(), "unsigned int<12>");
			const auto &results = callIn(program, "both").types;
			ASSERT_EQ(results.size(), 2u);
			EXPECT_EQ(results[0].spelling(), "int<13>");
			EXPECT_EQ(results[1].spelling(), "int<13>?");

			const std::string zero = "fn<T> zero<T: int<_>>() = 0;\n";
			expectError(zero + "fn<int?> f() = zero<int?>();", Code::UnsatisfiedGenericBound);
			expectError(zero + "fn<float?> f() = zero();", Code::UnsatisfiedGenericBound);
			expectError("fn<T> keep<T: int<_>>(T n) = n; fn<int?> f(int? n) = keep(n);", Code::UnsatisfiedGenericBound);
			expectError("fn<T, T> pair<T: int<_>>() = 1, 2; fn<int<8>?, int<16>> f() = pair();", Code::GenericInferenceFailed);
		}

		TEST (SemanticGenerics, ResultInferenceRespectsNullableTypeArguments) {
			const CheckedProgram program = checkSource(R"(typedef<class> Item(int seed) { pub Item() : (0) {} }
fn<T> create<T: new()>() = T::new();
fn<T> missing<T: Item?>() = null;
fn<T> wait<T>() { while (true) {} }
fn<Item?> built() = create();
fn<Item?> absent() = missing();
fn<int?> unconstrained() = wait();
)");
			EXPECT_EQ(callIn(program, "built").types.front().spelling(), "Item");
			EXPECT_EQ(callIn(program, "absent").types.front().spelling(), "Item?");
			EXPECT_EQ(callIn(program, "unconstrained").types.front().spelling(), "int?");
			expectError(R"(typedef<struct> Box<T> { pub T value; }
fn<Box<T>> make<T: int<_>>() { while (true) {} }
fn<Box<int?>> f() = make();)",
			            cde::DiagnosticCode::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, ChecksSignedIntegerWidthBounds) {
			using Code                   = cde::DiagnosticCode;
			const std::string definition = "fn<T> twice<T: int<_>>(T n) = n + n;\n";
			for (const char *type : { "int", "int<1>", "int<129>", "isize" }) {
				SCOPED_TRACE(type);
				EXPECT_NO_THROW(checkSource(definition + "fn<" + type + "> f(" + type + " n) = twice(n);"));
			}
			for (const char *type : { "bool", "float<64>", "unsigned int", "usize", "int?", "int[]" }) {
				SCOPED_TRACE(type);
				expectError(definition + "fn f(" + type + " n) { twice(n); }", Code::UnsatisfiedGenericBound);
			}
			expectError("fn f<T: int<_> & new()>() {}", Code::InvalidGenericBound);
			EXPECT_NO_THROW(checkSource(R"(
typedef<class> Base(int seed) { pub Base() : (0) {} pub virtual mt<T> twice<T: int<_>>(T n) = n + n; }
typedef<class> Child : Base { pub override mt<U> twice<U>(U n) = n + n; }
fn<int> use(Child child) = child.twice(21);
)"));
		}

		TEST (SemanticGenerics, ChecksUnsignedIntegerWidthBounds) {
			using Code                   = cde::DiagnosticCode;
			const std::string definition = "fn<T> half<T: unsigned int<_>>(T n) = n >> 1;\n";
			for (const char *type : { "unsigned int", "unsigned int<12>", "unsigned int<129>", "usize" }) {
				SCOPED_TRACE(type);
				EXPECT_NO_THROW(checkSource(definition + "fn<" + type + "> f(" + type + " n) = half(n);"));
			}
			for (const char *type : { "bool", "float", "int", "int<12>", "isize", "usize?", "unsigned int[]" }) {
				SCOPED_TRACE(type);
				expectError(definition + "fn f(" + type + " n) { half(n); }", Code::UnsatisfiedGenericBound);
			}
			expectError("fn f<T: unsigned int<_> & int<_>>() {}", Code::InvalidGenericBound);
			expectError(definition + "fn<S> wrong<S: int<_>>(S n) = half(n);", Code::UnsatisfiedGenericBound);
			expectError("fn<T> keep<T: int<_>>(T n) = n; fn<U> wrong<U: unsigned int<_>>(U n) = keep(n);", Code::UnsatisfiedGenericBound);
			EXPECT_NO_THROW(checkSource(definition + R"(
fn<U> forward<U: operator == & unsigned int<_>>(U n) = half(n);
typedef<class> Base(int seed) { pub Base() : (0) {} pub virtual mt<T> shift<T: unsigned int<_>>(T n) = n >> 1; }
typedef<class> Child : Base { pub override mt<U> shift<U>(U n) = half(n); }
fn<usize> use(Child child, usize n) = child.shift(forward(n));
)"));
		}

		TEST (SemanticGenerics, ChecksFloatingWidthBounds) {
			using Code                   = cde::DiagnosticCode;
			const std::string definition = "fn<T> plus<T: float<_>>(T n) = n + 0.5;\n";
			for (const char *type : { "float<16>", "float", "float<32>", "float<64>" }) {
				SCOPED_TRACE(type);
				EXPECT_NO_THROW(checkSource(definition + "fn<" + type + "> f(" + type + " n) = plus(n);"));
			}
			for (const char *type : { "bool", "int", "unsigned int", "float?", "float[]" }) {
				SCOPED_TRACE(type);
				expectError(definition + "fn f(" + type + " n) { plus(n); }", Code::UnsatisfiedGenericBound);
			}
			expectError("fn f<T: float<_> & int<_>>() {}", Code::InvalidGenericBound);
			expectError(definition + "fn<U> wrong<U: int<_>>(U n) = plus(n);", Code::UnsatisfiedGenericBound);
			expectError("fn<T> big<T: float<_>>() = 7e4; fn<float<16>> f() = big<float<16>>();", Code::FloatRange);
			EXPECT_NO_THROW(checkSource(definition + R"(
fn<U> forward<U: operator == & float<_>>(U n) = plus(n);
typedef<class> Base(int seed) { pub Base() : (0) {} pub virtual mt<T> shift<T: float<_>>(T n) = n + 0.5; }
typedef<class> Child : Base { pub override mt<U> shift<U>(U n) = plus(n); }
fn<float<16>> use(Child child, float<16> n) = child.shift(forward(n));
)"));
		}

		TEST (SemanticGenerics, WidthBoundsInferFromLiteralArgumentsAndCompatibleResults) {
			using Code                   = cde::DiagnosticCode;
			const std::string definition = "fn<T> keep<T: unsigned int<_>>(T n) = n;\n";
			EXPECT_NO_THROW(checkSource(definition + R"(
fn<unsigned int<97>> shifted() = keep(1 << 80);
fn<unsigned int<12>?> lifted() = keep(42);
fn<T> first<T: unsigned int<_>>(T[] values) = values[0];
fn test() { def n = first([42, 1]); }
)"));
			expectError(definition + "fn f(int n) { keep(n); }", Code::UnsatisfiedGenericBound);
			expectError(definition + "fn f() { keep(42 -> int); }", Code::UnsatisfiedGenericBound);
			expectError(definition + "fn f() { keep(-1); }", Code::NoMatchingCall);
			expectError(definition + "fn f() { keep(4294967296); }", Code::NoMatchingCall);
			expectError(definition + "fn f() { unsigned int<8> n = keep(256); }", Code::NoMatchingCall);
			expectError("fn<T> keep<T: float<_>>(T n) = n; fn f() { keep(42); }", Code::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, NestedDefaultsYieldToTypedArgumentsAndResults) {
			const CheckedProgram program = checkSource(R"(fn<T> keep<T: unsigned int<_>>(T n) = n;
fn<T> sum<T: unsigned int<_>>(T x, T y) = x + y;
fn<T> identity<T>(T n) = n;
fn<T> make<T: unsigned int<_> = unsigned int>(T n ?: 42) = n;
fn<T?> empty<T = int>() = null;
fn<unsigned int<8>> nested() = keep(keep(42));
fn<unsigned int<8>> deep() = keep(identity(keep<_>(42)));
fn<unsigned int<8>> explicitWidth() = keep<unsigned int<8>>(42);
fn<unsigned int<8>?> nullable() = keep(make());
fn<unsigned int<8>> left(unsigned int<8> n) = sum(keep(2), n);
fn<unsigned int<8>> right(unsigned int<8> n) = sum(n, keep(2));
fn<unsigned int<8>> named(unsigned int<8> n) = sum(y = n, x = keep(2));
fn<unsigned int<8>> literals() = sum(keep(40), 2);
fn<string?> optional() = identity(empty());
fn<int> take(unsigned int<8> n) = n -> int;
fn<int> throughParameter() = take(keep(keep(42)));)");
			const auto          *byte    = callIn(program, "explicitWidth").instance;
			ASSERT_NE(byte, nullptr);
			for (const char *name : { "nested", "deep", "nullable" }) {
				SCOPED_TRACE(name);
				EXPECT_EQ(callIn(program, name).instance, byte);
			}
			const auto &call = dynamic_cast<const CallExpression &>(bodyExpression(program.units.front()->getGlobals().at("nested").front()));
			EXPECT_EQ(program.expressions.at(call.suppliedArguments.front().expression.get()).instance, byte);
			for (const char *name : { "left", "right", "named", "literals" }) {
				SCOPED_TRACE(name);
				EXPECT_EQ(callIn(program, name).types.front().spelling(), "unsigned int<8>");
			}
			EXPECT_EQ(callIn(program, "optional").types.front().spelling(), "string?");
		}

		TEST (SemanticGenerics, EnclosingCallsCanResolveConflictingDefaultsAndLiteralRanges) {
			const std::string    definition = R"(fn<T> keep<T: unsigned int<_>>(T n) = n;
fn<T> sum<T: unsigned int<_>>(T x, T y) = x + y;
fn<T> small<T: unsigned int<_> = unsigned int<8>>(T n ?: 40) = n;
fn<T> medium<T: unsigned int<_> = unsigned int<16>>(T n ?: 2) = n;
fn<int> take(unsigned int<8> n) = 1;
fn<int> take(unsigned int<16> n) = 2;
)";
			const CheckedProgram program    = checkSource(definition + R"(fn<unsigned int<24>> shared() = keep(sum(small(), medium()));
fn<int> selected() = take(keep(keep(256)));)");
			EXPECT_EQ(callIn(program, "shared").types.front().width, 24u);
			EXPECT_EQ(callIn(program, "selected").argumentContract, &program.units.front()->getGlobals().at("take")[1]);
			expectError(definition + "fn f() { sum(small(), medium()); }", cde::DiagnosticCode::GenericInferenceFailed);
			expectError(definition + "fn f() { take(keep(keep(42))); }", cde::DiagnosticCode::AmbiguousCall);

			std::string nested = "42";
			for (unsigned i = 0; i < 24; ++i) nested = "keep(" + nested + ")";
			EXPECT_NO_THROW(checkSource(definition + "fn<unsigned int<8>> deep() = " + nested + ";"));
		}

		TEST (SemanticGenerics, NestedInferenceKeepsExplicitWidthsAndRejectsInvalidLiterals) {
			using Code                   = cde::DiagnosticCode;
			const std::string definition = R"(fn<T> keep<T: unsigned int<_>>(T n) = n;
fn<T> sum<T: unsigned int<_>>(T x, T y) = x + y;
)";
			expectError(definition + "fn f(unsigned int<8> x, unsigned int n) { sum(x, keep(n)); }", Code::GenericInferenceFailed);
			expectError(definition + "fn f(unsigned int<8> x) { sum(keep<unsigned int>(2), x); }", Code::GenericInferenceFailed);
			expectError(definition + "fn f() { unsigned int<8> n = keep(keep(256)); }", Code::NoMatchingCall);
			expectError(definition + "fn f() { unsigned int<8> n = keep(keep(-1)); }", Code::NoMatchingCall);
			expectError(definition + "fn f() { keep(keep(1 -> int)); }", Code::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, NumericExpressionsDeferOnlyDefaultedWidths) {
			using Code                      = cde::DiagnosticCode;
			const std::string    definition = R"(fn<T> keep<T: unsigned int<_>>(T n) = n;
fn<T> first<T: unsigned int<_>>(T[] ns) = ns[0];
fn<T> cell<T: unsigned int<_>>(T[][] xs) = xs[0][0];
fn<T> small<T: unsigned int<_> = unsigned int<8>>(T n ?: 40) = n;
fn<T> medium<T: unsigned int<_> = unsigned int<16>>(T n ?: 2) = n;
)";
			const CheckedProgram program    = checkSource(definition + R"(
fn<unsigned int<8>> matrix() = cell([[keep(42)]]);
fn<unsigned int<8>> branch(bool flag) = keep(if (flag) keep(42) else keep(1));
fn<unsigned int<24>> common() = first([small(), medium()]);
)");
			EXPECT_EQ(callIn(program, "matrix").types.front().width, 8u);
			EXPECT_EQ(callIn(program, "branch").types.front().width, 8u);
			EXPECT_EQ(callIn(program, "common").types.front().width, 24u);
			expectError(definition + "fn f() { def a = [small(), medium()]; }", Code::InvalidArray);
			expectError(definition + "fn f(unsigned int<8> n) { def a = keep<unsigned int>(2) + n; }", Code::MixedIntegers);
			expectError(definition + "fn f(unsigned int n) { unsigned int<8> a = keep(n) + 2; }", Code::TypeMismatch);
			expectError(definition + "fn f(unsigned int n) { unsigned int<8> a = first([keep(n), keep(1)]); }", Code::TypeMismatch);
			expectError(definition + "fn f() { unsigned int<8> a = keep(256) + 2; }", Code::NoMatchingCall);
			expectError(definition + "fn f() { unsigned int<8> a = first([keep(256)]); }", Code::NoMatchingCall);

			std::string nested = "keep(1)";
			for (unsigned i = 0; i < 24; ++i) nested = "keep(" + nested + " + 1)";
			EXPECT_NO_THROW(checkSource(definition + "fn<unsigned int<8>> deep() = " + nested + ";"));
		}

		TEST (SemanticGenerics, ReportsConflictingEvidenceAtBothArgumentsAndTheDeclaration) {
			using Code = cde::DiagnosticCode;
			try {
				checkSource("fn pick<T>(T a, T b) {}\nfn use(int a,bool b) { pick(\n a,\n b); }");
				FAIL() << "Expected incompatible type evidence";
			} catch (const cde::ClothDiagnostic &error) {
				EXPECT_EQ(error.getCode(), Code::GenericInferenceFailed);
				const std::vector<cde::SourceLabel> &v_labels = error.getSourceLabels();
				ASSERT_EQ(v_labels.size(), 3u);
				EXPECT_EQ(v_labels[0].span.startLine, 3u);
				EXPECT_EQ(v_labels[1].span.startLine, 4u);
				EXPECT_EQ(v_labels[2].span.startLine, 1u);
			}
			expectError("fn f<T>(T v) {}\nfn use() { f(null); }", Code::GenericInferenceFailed);
			expectError("fn f<T>(T[] v) {}\nfn use() { f([]); }", Code::GenericInferenceFailed);
			expectError("fn f<T>(T v) {}\nfn use() { f(2147483648); }", Code::NoMatchingCall);
			expectError("fn f<T>(T v) {}\nfn use() { f([2147483648]); }", Code::NoMatchingCall);
			expectError("fn f<T>(T a,T b) {}\nfn use(int<8> n) { f(128,n); }", Code::NoMatchingCall);
		}

		TEST (SemanticGenerics, UsesNominalViewsAndOnlyInfersWrittenPlaceholders) {
			const CheckedProgram cp_program = checkSource(R"(typedef<interface> View<T> {}
typedef<struct> Slot<T> { T value; }
typedef<class> Entry : View<Slot<string>> {}
fn read<T>(View<Slot<T>> item) {}
fn forward<U: View<Slot<string>>>(U item) { read(item); }
fn byInterface(Entry item) = read(item);
fn use(Entry item) { forward(item); }
fn<U> select<T,U = T>(T a,U b) = b;
fn<int<8>> placeholder(int<8> n) = select<bool,_>(true,n);
fn<bool> defaulted() = select<bool>(true,true);
typedef<class> Pair<A,B=int>(def<A> left, def<B> right) {
    pub mt<Pair<bool,int<8>>> narrow(int<8> n) = Pair<bool,_>::new(true,n);
    pub mt<Pair<bool,int>> ordinary() = Pair<bool>::new(true,1);
}
fn<Pair<bool,int<8>>> construct(Pair<bool,int> pair, int<8> n) = pair.narrow(n);
)");
			ASSERT_NE(callIn(cp_program, "byInterface").instance, nullptr);
			const DeclarationInfo &di_read = callIn(cp_program, "byInterface").instance->signature;
			EXPECT_EQ(di_read.parameters.front().spelling(), "View<Slot<string>>");
			EXPECT_EQ(callIn(cp_program, "placeholder").types.front().width, 8u);
			EXPECT_EQ(callIn(cp_program, "defaulted").types.front(), ResolvedType(KBoolean));
			EXPECT_EQ(callIn(cp_program, "construct").types.front().arguments().back().width, 8u);
			expectError("fn pick<T,U=int>(T a,U b) {}\nfn use(int<8> n) { pick<bool>(true,n); }", cde::DiagnosticCode::NoMatchingCall);
			expectError("fn pick<T,U>(T a,U b) {}\nfn use() { pick<bool>(true,1); }", cde::DiagnosticCode::GenericArity);
			expectError("typedef<class> Box<T> {}\nfn<Box<int>> use() = Box::new();", cde::DiagnosticCode::GenericInferenceFailed);
		}

		TEST (SemanticGenerics, ChecksDeclaredAndSubstitutedBoundsBeforeUse) {
			using Code = cde::DiagnosticCode;
			expectError("typedef<interface> I {}\nfn f<T:I & I>() {}", Code::InvalidGenericBound);
			expectError("fn f<T:new(int a) & new(int<32> b)>() {}", Code::InvalidGenericBound);
			expectError("typedef<class> Box<T> { mt f<T>(T x) {} }", Code::InvalidGenericParameter);
			expectError("fn f<T=T>() {}", Code::InvalidGenericArgument);
			expectError("typedef<struct> Box<T> { T value; }\nfn f<T=Box<U>,U=int>() {}", Code::InvalidGenericArgument);
			expectError("typedef<class> Box<T=Box<>> {}", Code::InvalidGenericArgument);
			expectError("typedef<class> Box<T> {}\nfn f<T:Box<T>[]>() {}", Code::InvalidGenericBound);
			expectError("typedef<interface> I<T> {}\ntypedef<interface> J : I<int> {}\nfn f<T:J & I<bool>>() {}", Code::ConflictingInterfaceApplication);
			const std::string s_source = "typedef<interface> I<N> {}\ntypedef<class> P : I<int> {}\nfn f<A,B,T: I<A> & I<B>>(T item) {}\n";
			EXPECT_NO_THROW(checkSource(s_source + "fn use(P item) { f<int,int,_>(item); }"));
			expectError(s_source + "fn use(P item) { f<int,bool,_>(item); }", Code::ConflictingInterfaceApplication);
			expectError("typedef<interface> I {}\nfn f<T:I>(T a) {}\nfn f<U:I>(U a,int b ?: 0) {}\nfn use() { f(1); }", Code::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, EqualityBoundChecksTypeArgumentsAndForwardsTheRequirement) {
			using Code              = cde::DiagnosticCode;
			const std::string equal = "fn<bool> same<T: operator ==>(T a,T b) = a == b;\n";
			const std::string plain = "typedef<struct> Plain { pub int value; }\n";
			EXPECT_NO_THROW(checkSource(equal + "fn<bool> f<U: operator ==>(U?[] a) = same(a,a);"));
			EXPECT_NO_THROW(checkSource(equal + "typedef<interface> I {}\nfn<bool> f<T: operator == & I>(T a) = a === a && same(a,a);"));
			EXPECT_NO_THROW(checkSource(equal + "fn<bool> f<T: operator == & int<_>>(T a) = same(a+a,a);\nfn<bool> use() = f(2);"));
			EXPECT_NO_THROW(checkSource(equal + "fn<bool> f<U>(U a) = same(a,a);"));
			EXPECT_NO_THROW(checkSource(equal + plain + "fn<bool> f(Plain?[] values) = same(values,values);"));
			EXPECT_NO_THROW(checkSource(plain + "fn unused<T: operator == = Plain>() {}"));
			expectError("fn f<T: operator == & operator ==>() {}", Code::InvalidGenericBound);
			expectError(equal + "typedef<struct> Key { operator ==(Key other) = true; }\nfn<bool> f(Key a) = same(a,a);", Code::UnsatisfiedGenericBound);
			EXPECT_NO_THROW(checkSource(equal + "typedef<struct> Key { pub operator !=(Key other) = false; }\nfn<bool> f(Key a) = same(a,a);"));
			expectError(equal + "typedef<struct> Key { pub operator ==(Key x) = true; pub operator ==(Key x, self) = true; }\n"
			                    "fn<bool> f(Key a) = same(a,a);",
			            Code::UnsatisfiedGenericBound);
			expectError("typedef<class> Box { pub def<string?> name = \"ok\"; }\n"
			            "fn<usize> f<T>(T a,T b,Box box) { if (box.name == null) return 0; bool result = a == b; return box.name::size; }",
			            Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(R"(
typedef<class> Base(int seed) { pub Base() : (0) {} pub virtual mt<bool> eq<T: operator ==>(T a, T b) = a == b; }
typedef<class> Child : Base { pub override mt<bool> eq<U>(U a, U b) = a == b; }
fn<bool> use(Child child) = child.eq("cloth", "cloth");
)"));
		}

		TEST (SemanticGenerics, ChecksConcreteEqualityWhenSpecializingAnUnboundedComparison) {
			using Code             = cde::DiagnosticCode;
			const std::string same = "fn<bool> same<T>(T a, T b) = a == b;\n";
			expectError(same + "typedef<struct> Key { operator ==(Key other) = true; pub mt<bool> test() = same(self, self); }", Code::PrivateClassMember);
			expectError(same + "typedef<struct> Key { pub operator ==(Key a) = true; pub operator ==(Key a, self) = true; }\n"
			                   "fn<bool> test(Key key) = same(key, key);",
			            Code::OperatorMatch);
			const std::string functions = "fn<int> answer() = 42; fn<bool> use() { def f = answer; return same(f, f); }";
			expectError(same + functions, Code::IncomparableTypes);
			expectError("fn<bool> same<T: operator ==>(T a, T b) = a == b;\n" + functions, Code::UnsatisfiedGenericBound);
			expectError(R"(typedef<struct> Key {
    operator ==(Key other) = true;
    pub typedef<struct> Box<T> { T value; }
}
fn accept<T: operator ==>(T value) {}
fn use(Key.Box<Key> value) { accept(value); })",
			            Code::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, OnlyTheStandardLibraryNumberGrantsPrimitiveConformance) {
			using Code                            = cde::DiagnosticCode;
			const std::filesystem::path p_library = std::filesystem::path(__FILE__).parent_path() / "../../../../Stdlib/StandardLibrary/src";
			const std::function         check     = [&] (const std::string &source, Code code) {
				SCOPED_TRACE(source);
				Lexer l_lexer(source);
				try {
					CheckedProgram const cp_program(SymbolTable(Parser(l_lexer).parse()), {}, p_library);
					FAIL() << "Expected a semantic diagnostic";
				} catch (const cde::ClothDiagnostic &error) {
					EXPECT_EQ(error.getCode(), code) << error.what();
					ASSERT_FALSE(error.getSourceLabels().empty());
				}
			};
			for (const char *s_argument : { "bool", "char", "string", "float?", "int[]" })
				check(std::format("fn f<T: Number>() {{}}\nfn use() {{ f<{}>(); }}", s_argument), Code::UnsatisfiedGenericBound);
			check("fn f<T: Number>() {}\nfn unused<U>() { f<U>(); }", Code::UnsatisfiedGenericBound);
			check("fn f<T: Number?>() {}\nfn use() { f<int>(); }", Code::UnsatisfiedGenericBound);
			check("typedef<class> Local { pub typedef<interface> Number {} }\nfn f<T: Local.Number>() {}\nfn use() { f<int>(); }",
			      Code::UnsatisfiedGenericBound);
			check("fn f<T: Number[]>() {}\nfn use() { f<int[2]>(); }", Code::UnsatisfiedGenericBound);
			check("fn<bool> same<T: Number>(T a,T b) = a === b;", Code::IncomparableTypes);
			check("typedef<class> Empty : Number {}\nfn<T> sum<T:Number>(T v) = v+v;\nfn<Empty> use(Empty v) = sum(v);", Code::BinaryOperands);
			expectError("fn f<T:Number>() {}", Code::UnsupportedType);
			check("typedef<interface> Number {}\nfn f<T:Number>() {}\nfn use() { f<int>(); }", Code::UnsatisfiedGenericBound);
			expectError("typedef<interface> Number {}\nfn f<T:Number>() {}\nfn use() { f<int>(); }", Code::UnsatisfiedGenericBound);
			expectError("typedef<interface> Number {}\nfn<T> f<T:Number>(T v) = v+v;", Code::BinaryOperands);
		}

		TEST (SemanticGenerics, PreludeNumberYieldsToValueStateAndTypeParameterNames) {
			const std::filesystem::path library = std::filesystem::path(__FILE__).parent_path() / "../../../../Stdlib/StandardLibrary/src";
			Lexer                       lexer(R"(typedef<class> Choice { pub operator is(Choice other) = true; }
typedef<class> Gate { pub default state<void> Number {} }
fn<bool> compare(Choice a, Choice Number) = a is Number;
fn<bool> active(Gate g) = g is Number;
fn change(Gate g) = g -> Number;
fn<bool> numeric(int n) = n is Number;
fn<Number> identity<Number>(Number value) = value;
fn<string> text() = identity("ok");)");
			const CheckedProgram        program(SymbolTable(Parser(lexer).parse()), {}, library);
			const auto                 &globals = program.units.front()->getGlobals();
			EXPECT_EQ(callIn(program, "compare").argumentContract, &globals.at("Choice").front().members.at("is").front());
			const auto *state = &globals.at("Gate").front().members.at("Number").front();
			EXPECT_EQ(callIn(program, "active").symbol, state);
			EXPECT_EQ(callIn(program, "change").symbol, state);
			EXPECT_TRUE(callIn(program, "numeric").primitiveMatchesTest);
			EXPECT_EQ(callIn(program, "text").types, ResultTypes{ ResolvedType(KString) });
		}

		TEST (SemanticGenerics, SpecializesFieldsMetadataAndCapturedLocalsOnEachReceiver) {
			const CheckedProgram cp_program = checkSource(R"(typedef<struct> Box<T> {
    T? saved;
    pub mt<typeinfo> metadata() = T::type;
    pub mt<T?> copy(T item) { T held = { return item; }; return held; }
}
fn<typeinfo> first(Box<int> box) = box.metadata();
fn<typeinfo> second(Box<int?> box) = box.metadata();
fn<int?> value(Box<int> box) = box.copy(1);
fn<int?> optional(Box<int?> box) = box.copy(null);
)");
			const Symbol        &sym_box    = cp_program.units.front()->getGlobals().at("Box").front();
			const Symbol        &sym_saved  = sym_box.members.at("saved").front();
			const Expression    &e_metadata = bodyExpression(sym_box.members.at("metadata").front());
			ResolvedType         rt_nullable(KInteger);
			rt_nullable.suffixes.emplace_back(NullableSuffix{});
			const GenericInstance &gi_plain =
			    cp_program.instances.at({ .declaration = &sym_box, .receiver = std::nullopt, .arguments = { ResolvedType(KInteger) } });
			const GenericInstance &gi_optional = cp_program.instances.at({ .declaration = &sym_box, .receiver = std::nullopt, .arguments = { rt_nullable } });
			EXPECT_EQ(gi_plain.fields.at(&sym_saved), rt_nullable);
			EXPECT_EQ(gi_optional.fields.at(&sym_saved), rt_nullable);
			const GenericInstance *gi_first = callIn(cp_program, "first").instance, *gi_second = callIn(cp_program, "second").instance;
			ASSERT_NE(gi_first, nullptr);
			ASSERT_NE(gi_second, nullptr);
			EXPECT_NE(gi_first, gi_second);
			EXPECT_EQ(gi_first->body.expressions.at(&e_metadata).representedType, ResolvedType(KInteger));
			EXPECT_EQ(gi_second->body.expressions.at(&e_metadata).representedType, rt_nullable);
			const CallableSignature &cs_copy   = *std::get<const CallableSignature *>(sym_box.members.at("copy").front().declaration);
			const auto              &rs_return = dynamic_cast<const ReturnStatement &>(*std::get<BlockBody>(cs_copy.executableBody()->value).statements.back());
			const GenericInstance   *gi_value = callIn(cp_program, "value").instance, *gi_maybe = callIn(cp_program, "optional").instance;
			ASSERT_NE(gi_value, nullptr);
			ASSERT_NE(gi_maybe, nullptr);
			EXPECT_EQ(gi_value->body.expressions.at(rs_return.value.get()).types, ResultTypes{ ResolvedType(KInteger) });
			EXPECT_EQ(gi_maybe->body.expressions.at(rs_return.value.get()).types, ResultTypes{ rt_nullable });
		}

		TEST (SemanticGenerics, RetainsBothTheVirtualContractAndTheOverridingInstance) {
			const CheckedProgram  cp_program = checkSource(R"(typedef<class> Base<T>(int seed) {
    pub Base() : (0) {}
    pub virtual mt<U> read<U>(U value) = value;
}
typedef<class> Child<T> : Base<T> {
    pub override mt<V> read<V>(V renamed) = renamed;
}
fn<bool> use(Child<int> child) = child.read<bool>(value=true);
)");
			const ExpressionInfo &ei_call    = callIn(cp_program, "use");
			ASSERT_NE(ei_call.contractInstance, nullptr);
			ASSERT_NE(ei_call.instance, nullptr);
			EXPECT_NE(ei_call.contractInstance, ei_call.instance);
			const SymbolScope &ss_globals = cp_program.units.front()->getGlobals();
			const Symbol      &sym_base = ss_globals.at("Base").front(), &sym_child = ss_globals.at("Child").front();
			EXPECT_EQ(ei_call.argumentContract, &sym_base.members.at("read").front());
			EXPECT_EQ(ei_call.symbol, &sym_child.members.at("read").front());
			EXPECT_EQ(ei_call.contractInstance->body.expressions.at(&bodyExpression(*ei_call.argumentContract)).types, ResultTypes{ ResolvedType(KBoolean) });
			EXPECT_EQ(ei_call.instance->body.expressions.at(&bodyExpression(*ei_call.symbol)).types, ResultTypes{ ResolvedType(KBoolean) });
		}

		TEST (SemanticGenerics, InfersConstructionIndependentlyOfTheEnclosingReceiver) {
			const CheckedProgram   cp_program = checkSource(R"(typedef<class> Box<T>(T value) {
    pub mt<Box<bool>> make() = Box::new(true);
}
fn<Box<bool>> use(Box<int> box) = box.make();
)");
			const Symbol          &sym_box    = cp_program.units.front()->getGlobals().at("Box").front();
			const Expression      &e_make     = bodyExpression(sym_box.members.at("make").front());
			const GenericInstance *gi_method  = callIn(cp_program, "use").instance;
			ASSERT_NE(gi_method, nullptr);
			const ExpressionInfo &ei_new = gi_method->body.expressions.at(&e_make);
			ASSERT_NE(ei_new.instance, nullptr);
			ASSERT_EQ(ei_new.types.size(), 1u);
			EXPECT_EQ(ei_new.types.front().arguments(), ResultTypes{ ResolvedType(KBoolean) });
			EXPECT_EQ(ei_new.instance->signature.parameters, ResultTypes{ ResolvedType(KBoolean) });
		}

		TEST (SemanticGenerics, PreservesTheOverloadProvenByANominalBound) {
			const CheckedProgram   cp_program = checkSource(R"(typedef<class> Base(int seed) {
    pub Base() : (0) {}
    pub mt<int> pick(Base x) = 1;
}
typedef<class> Child : Base { pub mt<bool> pick(Child x) = true; }
fn<int> read<T: Base>(T value) = value.pick(value);
fn<int> use(Child item) = read(item);
)");
			const SymbolScope     &ss_globals = cp_program.units.front()->getGlobals();
			const Expression      &e_pick     = bodyExpression(ss_globals.at("read").front());
			const GenericInstance *gi_read    = callIn(cp_program, "use").instance;
			ASSERT_NE(gi_read, nullptr);
			EXPECT_EQ(gi_read->body.expressions.at(&e_pick).symbol, &ss_globals.at("Base").front().members.at("pick").front());
			EXPECT_EQ(gi_read->body.expressions.at(&e_pick).argumentContract, cp_program.expressions.at(&e_pick).argumentContract);
			expectError(R"(fn<string> pick(int x) = "integer";
fn<bool> pick<T>(T x) = true;
fn<bool> read<T>(T value) = pick(value);
fn<bool> use() = read(1);)",
			            cde::DiagnosticCode::ReturnType);
		}

		TEST (SemanticGenerics, BoundedCallKeepsBaseLabelsAndDefaultsWhenSelectingAChildOverride) {
			const CheckedProgram program      = checkSource(R"(typedef<class> Base(int seed) {
    pub Base() : (0) {}
    pub virtual mt<int> pick(int count ?: 7, Base item) = count;
}
typedef<class> Child<U> : Base {
    pub override mt<int> pick(int renamedCount, Base renamedItem) = renamedCount;
    pub mt<bool> pick(Child<U> item) = true;
}
fn<int> read<T: Base>(T value) = value.pick(item=value);
fn<int> use(Child<string> child) = read(child);
fn<bool> direct(Child<string> child) = child.pick(item=child);
)");
			const SymbolScope   &globals      = program.units.front()->getGlobals();
			const Symbol        &contract     = globals.at("Base").front().members.at("pick").front();
			const auto          &childMethods = globals.at("Child").front().members.at("pick");
			EXPECT_EQ(callIn(program, "direct").symbol, &childMethods.back());

			const Expression &site = bodyExpression(globals.at("read").front());
			EXPECT_EQ(program.expressions.at(&site).argumentContract, &contract);
			const GenericInstance *read = callIn(program, "use").instance;
			ASSERT_NE(read, nullptr);
			const ExpressionInfo &call = read->body.expressions.at(&site);
			EXPECT_EQ(call.argumentContract, &contract);
			EXPECT_EQ(call.parameterForArgument, std::vector<std::size_t>{ 1 });
			EXPECT_EQ(call.omittedParameters, std::vector<std::size_t>{ 0 });
			EXPECT_EQ(call.symbol, &childMethods.front());
			if (!call.dispatch) FAIL() << "Expected virtual dispatch for the specialized call";
			EXPECT_EQ(call.dispatch->kind, DispatchKind::Virtual);
			EXPECT_EQ(call.dispatch->contract.symbol, &contract);
			const ResolvedType &child = program.declarations.at(&globals.at("use").front()).parameters.front();
			EXPECT_EQ(call.instance, &program.instances.at({ .declaration = &childMethods.front(), .receiver = child, .arguments = {} }));
		}

		TEST (SemanticGenerics, ClassBoundKeepsTheInterfaceContractAndSelectsTheChildOverride) {
			const CheckedProgram   program        = checkSource(R"(typedef<interface> Reader {
    pub mt<int> read(int amount ?: 2) = default (amount);
}
typedef<class> Base : Reader { pub Base(int tag) : () {} }
typedef<class> Child : Base(0) {
    pub Child(int tag) : () {}
    pub override mt<int> read(int renamed) = renamed + 40;
}
fn<int> invoke<T: Base>(T value) = value.read();
fn<int> use(Child value) = invoke(value);
)");
			const SymbolScope     &globals        = program.units.front()->getGlobals();
			const Symbol          &contract       = globals.at("Reader").front().members.at("read").front();
			const Symbol          &implementation = globals.at("Child").front().members.at("read").front();
			const Expression      &site           = bodyExpression(globals.at("invoke").front());
			const GenericInstance *instance       = callIn(program, "use").instance;
			ASSERT_NE(instance, nullptr);
			const ExpressionInfo &call = instance->body.expressions.at(&site);
			EXPECT_EQ(call.argumentContract, &contract);
			EXPECT_EQ(call.omittedParameters, std::vector<std::size_t>{ 0 });
			EXPECT_EQ(call.symbol, &implementation);
			if (!call.dispatch) FAIL() << "Expected interface dispatch through the class bound";
			EXPECT_EQ(call.dispatch->kind, DispatchKind::Interface);
			EXPECT_EQ(call.dispatch->receiver.declaration, &globals.at("Base").front());
			EXPECT_EQ(call.dispatch->contract.symbol, &contract);
		}

		TEST (SemanticGenerics, ConstructorsAndTypeTestsResolveShadowedTypeNames) {
			using Code                        = cde::DiagnosticCode;
			const CheckedProgram  cp_program  = checkSource(R"(using std::system;
typedef<class> Item(int ignored) { pub Item() : (0) {} }
fn<Item> concrete(int Item) = Item::new();
fn<T> create<T: new()>(int T) = T::new();
fn<Item> closed() = create<Item>(4);
fn<bool> matches<T>(T value, int T) = value is T;
fn<bool> check(Item value) = matches<Item>(value, 3);
fn<bool> stopped() = std::exit(0) is Item;
typedef<class> Holder(def<int> Item) { pub mt<Item> copy(Item item) = item; }
)",
			                                                {}, STANDARD_LIBRARY);
			const SymbolScope    &ss_globals  = cp_program.units.front()->getGlobals();
			const Symbol         &sym_item    = ss_globals.at("Item").front();
			const ExpressionInfo &ei_concrete = callIn(cp_program, "concrete");
			ASSERT_NE(ei_concrete.symbol, nullptr);
			EXPECT_EQ(ei_concrete.symbol->kind, SymbolKind::Constructor);
			EXPECT_EQ(ei_concrete.symbol->visibility, Visibility::Public);
			EXPECT_EQ(ei_concrete.types.front().declaration, &sym_item);
			const ExpressionInfo &ei_stopped = callIn(cp_program, "stopped");
			EXPECT_FALSE(ei_stopped.fallsThrough);
			EXPECT_EQ(ei_stopped.testedType, ei_concrete.types.front());
			const GenericInstance *gi_closed = callIn(cp_program, "closed").instance;
			ASSERT_NE(gi_closed, nullptr);
			const ExpressionInfo &ei_construction = gi_closed->body.expressions.at(&bodyExpression(ss_globals.at("create").front()));
			EXPECT_EQ(ei_construction.symbol, ei_concrete.symbol);
			EXPECT_EQ(ei_construction.argumentContract, callIn(cp_program, "create").argumentContract);
			const Expression     &e_test  = bodyExpression(ss_globals.at("matches").front());
			const ExpressionInfo &ei_open = cp_program.expressions.at(&e_test);
			ASSERT_TRUE(ei_open.testedType);
			EXPECT_EQ(ei_open.testedType->parameter, cp_program.declarations.at(&ss_globals.at("matches").front()).parameters.front().parameter);
			EXPECT_TRUE(cp_program.valueTests.empty());
			const GenericInstance *gi_check = callIn(cp_program, "check").instance;
			ASSERT_NE(gi_check, nullptr);
			EXPECT_EQ(gi_check->body.expressions.at(&e_test).testedType, ei_concrete.types.front());
			expectError("fn f(int n) { n::new(); }", Code::InvalidClassLifecycle);
			EXPECT_NO_THROW(checkSource("typedef<class> Item(int seed) {}\nfn<Item> f(int Item) = Item::new(1);"));
		}

		TEST (SemanticGenerics, ConstructorOnlyBoundsSupplyTheObjectView) {
			using Code = cde::DiagnosticCode;
			EXPECT_NO_THROW(checkSource(R"(fn<Object> forward<U: Object>(U obj) = obj;
fn<Object> erase<T: new()>(T item) = item;
fn<Object> next<T: new(int n)>(T item) = forward(item);
fn<Object?> nullable<T: new()>(T? item) = item;
fn<Object> constructed<T: new()>() = T::new();
)"));
			expectError("fn<Object> erase<T>(T item) = item;", Code::ReturnType);
			expectError("fn<Object> erase<T: new()>(T? item) = item;", Code::ReturnType);
			expectError("fn make<T: new()>() {}\nfn run() { make<int>(); }", Code::UnsatisfiedGenericBound);
			expectError("typedef<struct> S { int x; }\nfn make<T: new()>() {}\nfn run() { make<S>(); }", Code::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, BindsGuaranteedConstructionToItsDeclaredLabelsAndDefaults) {
			const CheckedProgram   cp_program = checkSource(R"(typedef<class> Item {
    pub Item(int renamed) : () {}
    pub Item(bool flag) : () {}
}
fn<T> build<T: new(int count ?: 4)>() = T::new();
fn<T> named<T: new(int count)>() = T::new(count=3);
fn<Item> byDefault() = build<Item>();
fn<Item> byName() = named<Item>();
)");
			const SymbolScope     &ss_globals = cp_program.units.front()->getGlobals();
			const Expression      &e_build    = bodyExpression(ss_globals.at("build").front());
			const GenericInstance *gi_build = callIn(cp_program, "byDefault").instance, *gi_named = callIn(cp_program, "byName").instance;
			ASSERT_NE(gi_build, nullptr);
			ASSERT_NE(gi_named, nullptr);
			const ExpressionInfo &ei_ctor = gi_build->body.expressions.at(&e_build);
			ASSERT_NE(ei_ctor.argumentContract, nullptr);
			ASSERT_NE(ei_ctor.symbol, nullptr);
			EXPECT_EQ(ei_ctor.argumentContract, cp_program.expressions.at(&e_build).argumentContract);
			EXPECT_NE(ei_ctor.symbol, ei_ctor.argumentContract);
			EXPECT_EQ(ei_ctor.contractInstance, gi_build);
			EXPECT_EQ(ei_ctor.omittedParameters, (std::vector<std::size_t>{ 0 }));
			const CallableSignature &cs_contract = *std::get<const CallableSignature *>(ei_ctor.argumentContract->declaration);
			EXPECT_EQ(gi_build->body.expressions.at(cs_contract.parameters.front().defaultValue.get()).types, ResultTypes{ ResolvedType(KInteger) });
			const CallableSignature &cs_ctor = *std::get<const CallableSignature *>(ei_ctor.symbol->declaration);
			EXPECT_EQ(cs_ctor.parameters.front().name.getLexeme(), "renamed");
			const ExpressionInfo &ei_named = gi_named->body.expressions.at(&bodyExpression(ss_globals.at("named").front()));
			EXPECT_EQ(ei_named.symbol, ei_ctor.symbol);
			EXPECT_EQ(ei_named.parameterForArgument, (std::vector<std::size_t>{ 0 }));
			EXPECT_NO_THROW(checkSource(R"(typedef<class> Hidden {
    Hidden(int n) : () {}
    pub mt<Hidden> build() = outer<Hidden>();
}
fn<T> outer<T: new(int value)>() = inner<T>();
fn<T> inner<T: new(int count)>() = T::new(count=1);)"));
			const std::string factory = "\nfn<T> make<T: new(int count)>() = T::new(1);\nfn<Hidden> use() = make<Hidden>();";
			EXPECT_NO_THROW(checkSource("typedef<class> Hidden(int n);" + factory));
			expectError("typedef<class> Hidden { Hidden(int n) : () {} }" + factory, cde::DiagnosticCode::UnsatisfiedGenericBound);
		}

		TEST (SemanticGenerics, ChecksUnusedDeclarationsAndReusesRecursiveInstances) {
			const CheckedProgram   cp_program = checkSource(R"(fn<T> left<T>(T x) = right(x);
fn<T> right<T>(T x) = left(x);
fn<int> start() = left(1);
)");
			const SymbolScope     &ss_globals = cp_program.units.front()->getGlobals();
			const GenericInstance *gi_left    = callIn(cp_program, "start").instance;
			ASSERT_NE(gi_left, nullptr);
			const GenericInstance *gi_right = gi_left->body.expressions.at(&bodyExpression(ss_globals.at("left").front())).instance;
			ASSERT_NE(gi_right, nullptr);
			EXPECT_EQ(gi_right->body.expressions.at(&bodyExpression(ss_globals.at("right").front())).instance, gi_left);
			EXPECT_EQ(cp_program.instances.size(), 2u);
			using Code = cde::DiagnosticCode;
			expectError("fn<T> unused<T>(T x) = missing;", Code::UnknownName);
			EXPECT_NO_THROW(checkSource("fn<bool> unused<T>(T? x, T? y) = x == y;"));
			expectError("fn<bool> distinct<T, U>(T x, U y) = x == y;", Code::IncomparableTypes);
			expectError("fn<T> unused<T>(T x) = x + 1;", Code::BinaryOperands);
			expectError("fn<T> unused<T>() = T::new();", Code::InvalidClassLifecycle);
			EXPECT_NO_THROW(checkSource("fn<bool> eq<T>(T[] a, T[] b) = a == b;"));
			expectError("fn<usize> bytes<T>(T? item) = item::size;", Code::UnknownProvider);
			expectError("typedef<class> Base {}\nfn unused<T: Base = int>() {}", Code::UnsatisfiedGenericBound);
			expectError("fn unused<T: int>() {}", Code::InvalidGenericBound);
			EXPECT_NO_THROW(checkSource("fn<bool> eq<T: new()>(T a, T b) = a == b;\nfn drop<T: new()>(T item) = item::delete;"));
			EXPECT_NO_THROW(checkSource("typedef<class> Base { pub mt<int> count() = 1; }\nfn<int> read<T: Base>(T item) = item.count();"));
		}

		TEST (SemanticGenerics, DistinguishesInlineStorageFromReferenceCycles) {
			using Code = cde::DiagnosticCode;
			expectError("typedef<struct> Loop { Loop next; }", Code::RecursiveStruct);
			expectError("typedef<struct> Loop<T> { Loop<T>?[]? next; }", Code::RecursiveStruct);
			expectError("typedef<struct> A<T> { B<T> next; }\ntypedef<struct> B<T> { A<T>? preceding; }", Code::RecursiveStruct);
			expectError("typedef<struct> Cell<T> { T value; }\ntypedef<struct> Loop { Cell<Loop> link; }", Code::RecursiveStruct);
			EXPECT_NO_THROW(checkSource("typedef<struct> Cell<T> { T value; }\nfn finite(Cell<Cell<int>> item) {}"));
			EXPECT_NO_THROW(checkSource(R"(typedef<struct> Slot<T> { Holder<T> owner; }
typedef<class> Holder<T>(def<Slot<T>?> slot ?: null);
fn use(Holder<int> item) {})"));
		}

		TEST (SemanticGenerics, ClassifiesTheApplicationAtTheDependencyLimit) {
			// Each call drops one type parameter and appends int until the substitution repeats.
			const auto shift = [] (unsigned count) {
				std::string s_parameters = "T0", s_arguments;
				for (unsigned u_index = 1; u_index < count; ++u_index) {
					s_parameters += std::format(",T{}", u_index);
					s_arguments += std::format("T{},", u_index);
				}
				return std::format("fn shift<{}>(){{shift<{}int>();}}", s_parameters, s_arguments);
			};
			EXPECT_NO_THROW(checkSource(shift(63)));
			expectError(shift(64), cde::DiagnosticCode::GenericDependencyLimit);
			expectError(shift(65), cde::DiagnosticCode::GenericTemplateDependencyLimit);
		}

		TEST (SemanticGenerics, StopsGrowingDependenciesEvenWithoutAClosedCall) {
			using Code = cde::DiagnosticCode;
			expectError("fn grow<T>() = grow<T[]>();", Code::GenericTemplateDependencyLimit);
			expectError("typedef<class> Pair<A,B> {}\nfn grow<T>() = grow<Pair<T,T>>();", Code::GenericTemplateDependencyLimit);
			expectError("typedef<class> Expands<T>(def<Expands<T[]>?> next ?: null);", Code::GenericTemplateDependencyLimit);
			expectError("typedef<class> Expands<T: Expands<Expands<T>>> {}", Code::GenericTemplateDependencyLimit);
		}

		TEST (SemanticGenerics, ChecksForMemberSignaturesThatCoincideAfterSubstitution) {
			const std::string s_methods = R"(typedef<class> Box<T> {
    mt put(T item) {}
    mt put(int item) {}
}
)";
			EXPECT_NO_THROW(checkSource(s_methods + "fn use(Box<bool> box) {}"));
			expectError(s_methods + "fn use(Box<int> box) {}", cde::DiagnosticCode::DuplicateMethod);
			expectError(s_methods + "fn unused<T>(Box<int> box) {}", cde::DiagnosticCode::DuplicateMethod);
			expectError(R"(typedef<class> Box<T> {
    Box(T item) : () {}
    Box(int item) : () {}
}
fn use(Box<int> box) {})",
			            cde::DiagnosticCode::InvalidClassMember);
		}

		TEST (SemanticGenerics, EnforcesTheClosedInstanceLimitAfterDuplicateLookup) {
			std::string s_source = "typedef<class> Box<T> {}\nfn main() {\n";
			for (unsigned u_width = 1; u_width <= 4096; ++u_width) s_source += std::format("Box<int<{}>>::type;\n", u_width);
			const CheckedProgram cp_program = checkSource(s_source + "Box<int<1>>::type;\n}");
			const Symbol        &sym_box    = cp_program.units.front()->getGlobals().at("Box").front();
			EXPECT_EQ(std::ranges::count_if(cp_program.instances,
			                                [&] (const std::pair<const InstanceKey, GenericInstance> &entry) { return entry.first.declaration == &sym_box; }),
			          4096);
			expectError(s_source + "Box<int<4097>>::type;\n}", cde::DiagnosticCode::GenericInstanceLimit);
		}

		TEST (SemanticGenerics, CountsNestingAfterSubstitution) {
			std::string s_argument = "int";
			for (unsigned u_layer = 0; u_layer < 255; ++u_layer) s_argument = "Box<" + s_argument + ">";
			const std::string s_types = "typedef<class> Box<T> {}\ntypedef<class> Uses<T>(def<";
			const std::string s_use   = "?> item ?: null);\nfn take(Uses<" + s_argument + "> value) {}";
			EXPECT_NO_THROW(checkSource(s_types + "Box<T>" + s_use));
			expectError(s_types + "Box<Box<T>>" + s_use, cde::DiagnosticCode::GenericSubstitutionNesting);
		}

		TEST (SemanticGenerics, SharesNestedArgumentsAndBoundsTheirDiagnosticSpelling) {
			std::string s_source = "typedef<class> Pair<A, B> {}\n";
			for (unsigned u_level = 0; u_level < 20; ++u_level) {
				s_source += std::format("fn<typeinfo> step{}<T>() = step{}<Pair<T, T>>();\n", u_level, u_level + 1);
			}
			const CheckedProgram   cp_program = checkSource(s_source + "fn<typeinfo> step20<T>() = T::type;\nfn<typeinfo> use() = step0<int>();");
			const SymbolScope     &ss_globals = cp_program.units.front()->getGlobals();
			const GenericInstance *gi_step    = callIn(cp_program, "use").instance;
			for (unsigned u_level = 0; u_level < 20; ++u_level) {
				ASSERT_NE(gi_step, nullptr);
				gi_step = gi_step->body.expressions.at(&bodyExpression(ss_globals.at(std::format("step{}", u_level)).front())).instance;
			}
			ASSERT_NE(gi_step, nullptr);
			const std::optional<ResolvedType> &opt_type = gi_step->body.expressions.at(&bodyExpression(ss_globals.at("step20").front())).representedType;
			ASSERT_TRUE(opt_type);
			EXPECT_EQ(opt_type->argumentDepth(), 20u);
			EXPECT_FALSE(opt_type->dependent());
			ASSERT_EQ(opt_type->arguments().size(), 2u);
			EXPECT_EQ(opt_type->arguments()[0].application, opt_type->arguments()[1].application);
			const std::string s_display = opt_type->spelling();
			EXPECT_LE(s_display.size(), 4096u);
			EXPECT_TRUE(s_display.ends_with("…"));
		}

	}
}
