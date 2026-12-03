// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstddef>
#include <gtest/gtest.h>
#include <string>

#include <cde/cloth_diagnostic.hpp>
#include <cde/diagnostic_code.hpp>
#include <semantic/target_layout.hpp>

#include "checked_program_test.hpp"

namespace cloth::test {
namespace {
using Code = cde::DiagnosticCode;

TEST (SemanticStorageReferences, RequiresExactWritableStorage) {
	const std::string bump = "fn bump(int& n) { n++; } ";
	for (const char *body : { "bump(1 + 2);", "int n := 2; bump(n);", "int<12> n = 2; bump(n);", "int n = { return 2; }; bump(n);",
	                          "int n { .constraint = 0..3 } = 2; bump(n);", "int? n = 2; bump(n);", "int n := 2; def p = &n;", "int n = 2; def v = *n;",
	                          "int n := 2; int& r = n;", "int n { .constraint = 0..3 } = 2; def p = &n;" })
		expectError(bump + "fn run() { " + body + " }", Code::InvalidStorageReference);
	expectError(bump + "fn run() { def f = bump; }", Code::FunctionValue);
	expectError("fn reset(int& n) { n = 9; n = 1; } fn run() { int n { .constraint = 0..3 } = 1; reset(n); }", Code::InvalidStorageReference);
	expectError("fn run() { int n = 1; int copy, int& alias = n, n; }", Code::InvalidStorageReference);
	expectError("fn run() { for (int& n <- [1, 2]) {} }", Code::InvalidStorageReference);
	expectError("fn run() { int n = 2; def p := &n; p = &n; }", Code::ImmutableBinding);
}

TEST (SemanticStorageReferences, ShowsBothExactOverloads) {
	for (const std::string reference : { "int&", "final int&" }) {
		SCOPED_TRACE(reference);
		const std::string functions = "fn f(int n) {} fn f(" + reference + " n) {} ";
		const char       *binding   = reference == "int&" ? "int n = 1;" : "int n := 1;";
		EXPECT_NO_THROW(checkSource(functions + "fn run() { f(3); }"));
		try {
			checkSource(functions + "fn run() { " + binding + " f(n); }");
			FAIL() << "Expected an ambiguous call";
		} catch (const cde::ClothDiagnostic &error) {
			EXPECT_EQ(error.getCode(), Code::AmbiguousCall);
			const auto &labels = error.getSourceLabels();
			ASSERT_EQ(labels.size(), 3u);
			EXPECT_NE(labels[1].text, labels[2].text);
			for (std::size_t i = 1; i < labels.size(); ++i) EXPECT_TRUE(labels[i].text == "f(int)" || labels[i].text == "f(" + reference + ")");
		}
	}
	expectError("fn f(int& x) {} fn f(final int& x) {}", Code::DuplicateFunction);
}

TEST (SemanticStorageReferences, ReadOnlyReferencesRequireExactEagerStorage) {
	const std::string read = "fn<int> read(final int& n) = n; ";
	EXPECT_NO_THROW(checkSource(read + "fn<int> relay(final int& n) { int& view := n; return read(view); } "
	                                   "fn<int> run(final int n, opt<int> v ?: read(n)) = v;"));
	for (const char *body : { "read(1 + 2);", "int<12> n := 2; read(n);", "int n = { return 2; }; read(n);", "int? n = 2; if (n != null) read(n);",
	                          "int[2] a = [1, 2]; read(a[0]);", "int& r := 3;" }) {
		SCOPED_TRACE(body);
		expectError(read + "fn run() { " + body + " }", Code::InvalidStorageReference);
	}
	expectError(read + "fn run() { def f = read; }", Code::FunctionValue);
	expectError("fn f(int x, final opt<int&> v ?: x) {}", Code::InvalidStorageReference);
}

TEST (SemanticStorageReferences, ReadOnlyAliasesCannotGrantWriteAccess) {
	const std::string prefix = "fn bump(int& x) { x++; } fn bad(final int& x) { int& view := x; ";
	for (const char *write : { "x = 1;", "view += 1;", "view++;", "x, view = 1, 2;" }) {
		SCOPED_TRACE(write);
		expectError(prefix + write + " }", Code::ImmutableBinding);
	}
	for (const char *borrow : { "int& alias = view;", "bump(x);", "bump(view);", "def p = &view;" }) {
		SCOPED_TRACE(borrow);
		expectError(prefix + borrow + " }", Code::InvalidStorageReference);
	}
	expectError("fn bad() { int n { .constraint = 0..3 } = 2; int& view := n; int& writer = view; }", Code::InvalidStorageReference);
}

TEST (SemanticStorageReferences, ReadOnlyPointerReferencesProtectTheSlot) {
	const std::string read = "fn<int> read(final int*& slot) = *slot; ";
	expectError(read + "fn run() { int n = 1; read(&n); }", Code::InvalidStorageReference);
	expectError("fn rebind(int*& slot) {}", Code::InvalidStorageReference);
	expectError("fn bad(final int*& slot, int* other) { slot = other; }", Code::ImmutableBinding);
	expectError("fn bad(final int*& slot) { int*& writer = slot; }", Code::InvalidStorageReference);
	expectError("fn bad(final int*& slot) { def p = &slot; }", Code::InvalidStorageReference);
	expectError("fn bad(final int**& slot) { int local = 1; *slot = &local; }", Code::PointerLifetime);
	expectError("fn bad(final int**& slot, final int* other) { *slot = other; }", Code::PointerLifetime);
}

TEST (SemanticStorageReferences, ChecksLifetimeAtEveryPointerWrite) {
	const std::string prefix = "fn run(bool flag) { int outer = 0; def p = &outer; ";
	for (const char *body : { "p = &inner;", "def pp = &p; *pp = &inner;", "int*& r = p; r = &inner;", "def pp = &p; def ppp = &pp; **ppp = &inner;",
	                          "def innerPtr = &inner; def pp = &p; pp = &innerPtr;" })
		expectError(prefix + "if (flag) { int inner = 2; " + body + " } }", Code::PointerLifetime);
	expectError("fn<int> run() { int n = 1; return &n; }", Code::PointerLifetime);
	expectError("fn<int*> run() { int n = 1; return &n; }", Code::PointerLifetime);
	expectError(prefix + "def array = [p]; }", Code::PointerLifetime);
	EXPECT_NO_THROW(checkSource(prefix + "if (flag) { def pp = &p; *pp = &outer; } }"));
}

TEST (SemanticStorageReferences, DirectCallsRequireTheDeclaredPointerType) {
	const std::string clear = "fn clear(int* p) { *p = 0; } ";
	EXPECT_NO_THROW(checkSource(clear + "fn relay(final int* p) { clear(p); } fn run() { int n = 1; relay(&n); }"));
	expectError(clear + "fn run() { int n = 1; clear(n); }", Code::NoMatchingCall);
	expectError(clear + "fn run() { int<8> n = 1; clear(&n); }", Code::NoMatchingCall);
	expectError(clear + "fn run() { clear(null); }", Code::NoMatchingCall);
	expectError(clear + "fn run() { int n := 1; clear(&n); }", Code::InvalidStorageReference);
	expectError(clear + "fn run() { def f = clear; }", Code::FunctionValue);
	expectError("fn<T> keep<T>(T x) = x; fn run() { int n = 1; def p = keep(&n); }", Code::NoMatchingCall);
	expectError("fn clear(final int* p) { int n = 0; p = &n; }", Code::ImmutableBinding);
	expectError("typedef<class> Box { pub mt clear(int* p) { *p = 0; } }", Code::InvalidStorageReference);
}

TEST (SemanticStorageReferences, BorrowedCallerSlotsKeepTheirOwnLifetimes) {
	EXPECT_NO_THROW(checkSource("fn store(int** slot) { *slot = &**slot; **slot = 7; } "
	                            "fn relay(int** slot) { store(slot); } fn run(int* p) { relay(&p); int local = 1; p = &local; }"));
	expectError("fn<int*> leak(int* p) = p;", Code::PointerLifetime);
	expectError("fn<T> stop<T>(int* p) = exit(1); fn run(int* p) { int* q = stop(p); }", Code::PointerLifetime);
	expectError("fn leak(int* p) { def values = [p]; }", Code::PointerLifetime);
	expectError("fn save(int** dst) { int n = 1; *dst = &n; }", Code::PointerLifetime);
	expectError("fn save(int** dst, final int* src) { *dst = src; }", Code::PointerLifetime);
	expectError("fn save(int** dst, int& other) { *dst = &other; }", Code::PointerLifetime);
	expectError("fn save(int** dst, int** src) { int*& r = *dst; r = *src; }", Code::PointerLifetime);
	expectError("fn save(int*** dst, int** src) { *dst = src; }", Code::PointerLifetime);
	expectError("fn save(int* p, bool condition) { if (condition) { int inner = 1; p = &inner; } }", Code::PointerLifetime);
}

TEST (SemanticStorageReferences, DefaultsCanReadBorrowedPointers) {
	EXPECT_NO_THROW(checkSource("fn<int> read(int* p, opt<int*> q ?: p, opt<int> n ?: *q) = n;"));
	expectError("fn clear(int* p) { *p = 0; } fn bad(int* p, opt<int> n ?: if (true) { clear(p); 1; } else 0) {}", Code::InvalidParameterDefault);
	expectError("fn bad(int* p, opt<int> n ?: if (true) { def q = p; *q = 0; 1; } else 0) {}", Code::InvalidParameterDefault);
	expectError("fn bad(int value, opt<int*> p ?: &value) {}", Code::InvalidStorageReference);
	expectError("fn bump(int& n) { n++; } fn bad(int* p, opt<int> n ?: if (true) { bump(*p); 1; } else 0) {}", Code::InvalidStorageReference);
}

TEST (SemanticStorageReferences, UsesTheTargetPointerWidthAtEachLevel) {
	for (const unsigned bits : { 32u, 64u }) {
		const auto          program = checkSource("fn f(int& n) { def p = &n; int** pp = &p; }", { .sizeBits = bits });
		const StorageLayout expected{ .size = bits / 8, .alignment = bits / 8 };
		const auto         &signature = program.declarations.at(&program.units.front()->getGlobals().at("f").front());
		EXPECT_EQ(program.storageLayout(signature.parameters.front()), expected);
		unsigned pointers = 0;
		for (const auto &[name, type] : program.localTypes) {
			if (!type.pointer()) continue;
			++pointers;
			EXPECT_EQ(program.storageLayout(type), expected) << name->getLexeme();
		}
		EXPECT_EQ(pointers, 2u);
	}
}
}
}
