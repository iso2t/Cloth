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
	                          "int n = 2; int& r := n;", "int n { .constraint = 0..3 } = 2; def p = &n;" })
		expectError(bump + "fn run() { " + body + " }", Code::InvalidStorageReference);
	expectError(bump + "fn run() { def f = bump; }", Code::FunctionValue);
	expectError("fn reset(int& n) { n = 9; n = 1; } fn run() { int n { .constraint = 0..3 } = 1; reset(n); }", Code::InvalidStorageReference);
	expectError("fn run() { int n = 1; int copy, int& alias = n, n; }", Code::InvalidStorageReference);
	expectError("fn run() { for (int& n <- [1, 2]) {} }", Code::InvalidStorageReference);
	expectError("fn run() { int n = 2; def p := &n; p = &n; }", Code::ImmutableBinding);
}

TEST (SemanticStorageReferences, ShowsBothExactOverloads) {
	try {
		checkSource("fn f(int n) {} fn f(int& n) {} fn run() { int n = 1; f(n); }");
		FAIL() << "Expected an ambiguous call";
	} catch (const cde::ClothDiagnostic &error) {
		EXPECT_EQ(error.getCode(), Code::AmbiguousCall);
		const auto &labels = error.getSourceLabels();
		ASSERT_EQ(labels.size(), 3u);
		EXPECT_NE(labels[1].text, labels[2].text);
		for (std::size_t i = 1; i < labels.size(); ++i) EXPECT_TRUE(labels[i].text == "f(int)" || labels[i].text == "f(int&)");
	}
}

TEST (SemanticStorageReferences, ChecksLifetimeAtEveryPointerWrite) {
	const std::string prefix = "fn run(bool flag) { int outer = 0; def p = &outer; ";
	for (const char *body : { "p = &inner;", "def pp = &p; *pp = &inner;", "int*& r = p; r = &inner;", "def pp = &p; def ppp = &pp; **ppp = &inner;",
	                          "def innerPtr = &inner; def pp = &p; pp = &innerPtr;" })
		expectError(prefix + "if (flag) { int inner = 2; " + body + " } }", Code::PointerLifetime);
	expectError("fn<int> run() { int n = 1; return &n; }", Code::PointerLifetime);
	expectError("fn<int*> run() { int n = 1; return &n; }", Code::PointerLifetime);
	expectError("fn save(int* p) {}", Code::PointerLifetime);
	expectError(prefix + "def array = [p]; }", Code::PointerLifetime);
	EXPECT_NO_THROW(checkSource(prefix + "if (flag) { def pp = &p; *pp = &outer; } }"));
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
