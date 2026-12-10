// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <string_view>

#include <cde/cloth_diagnostic.hpp>
#include <cde/diagnostic_code.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/target_layout.hpp>
#include <token/token.hpp>

namespace {

	using backend::test::checkProgram;
	using backend::test::nativeTargetWidths;
	using Code = cde::DiagnosticCode;

	void expectUnsupported (const std::string &source, Code code, std::string_view markedText, std::size_t line = 1, cloth::TargetLayout layout = {}) {
		SCOPED_TRACE(source);
		const cloth::CheckedProgram cp_program = checkProgram(source, layout, cloth::ProgramKind::Executable, backend::test::STANDARD_LIBRARY);
		try {
			const backend::LoweredModule lm_module(cp_program);
			FAIL() << "Expected a lowering diagnostic";
		} catch (const cde::ClothDiagnostic &error) {
			EXPECT_EQ(error.getCode(), code) << error.what();
			ASSERT_EQ(error.getSourceLabels().size(), 1u);
			const cloth::TokenSpan &ts_span = error.getSourceLabels().front().span;
			ASSERT_NE(ts_span.source, nullptr);
			EXPECT_EQ(ts_span.source->getPath(), "entry.co");
			ASSERT_EQ(ts_span.startLine, line);
			ASSERT_EQ(ts_span.endLine, line);
			std::istringstream iss_source(source);
			std::string        s_line;
			for (std::size_t st_index = 0; st_index < line; ++st_index) ASSERT_TRUE(std::getline(iss_source, s_line));
			EXPECT_EQ(s_line.substr(ts_span.startCol - 1, ts_span.endCol - ts_span.startCol), markedText);
		}
	}

	TEST (BackendLowering, LabelsUnsupportedStatementsInSourceOrder) {
		expectUnsupported("using std::system; fn<int> main() { def stop := std::exit(7); return 42; }", Code::UnsupportedLowering, "return 42");
		expectUnsupported("pub fn<int> main() { 1 is void; return 42; }", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("using std::system; pub fn<int> main() { return 42; std::exit(1); }", Code::UnsupportedLowering, "std::exit(1)");
		expectUnsupported("pub fn<int> main() { return 42; return 7; }", Code::UnsupportedLowering, "return 7");
		expectUnsupported("fn<int> main() { int a := 42; 1 is void; return a; }", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("fn<int> main() { return 42; int a := 7; }", Code::UnsupportedLowering, "int a := 7");
		expectUnsupported("fn<int> main() { int a = 42; return a; a = 7; }", Code::UnsupportedLowering, "a = 7");
		expectUnsupported("fn<int> main() { touch(); return 42; }\nfn<void> touch() { return; other(); }\nfn other() {}", Code::UnsupportedLowering, "other()",
		                  2);
		expectUnsupported("using std::system; fn<int> main() { if (true) { return 42; std::exit(1); } else { return 7; } }", Code::UnsupportedLowering,
		                  "std::exit(1)");
		expectUnsupported("using std::system; fn<int> main() { if (false) { return 42; } else { return 7; } std::exit(1); }", Code::UnsupportedLowering,
		                  "std::exit(1)");
		expectUnsupported("fn<int> main() { while (true) {} return 7; }", Code::UnsupportedLowering, "return 7");
		expectUnsupported("fn<int> main() { do {} while (true); return 7; }", Code::UnsupportedLowering, "return 7");
		expectUnsupported("using std::system; fn<int> main() { while (true) { break; std::exit(1); } return 7; }", Code::UnsupportedLowering, "std::exit(1)");
		expectUnsupported("fn<int> main() { do { continue; return 7; } while (false); return 42; }", Code::UnsupportedLowering, "return 7");
	}

	TEST (BackendLowering, LabelsUnsupportedConditionalArmExpressions) {
		expectUnsupported("fn<int> main() { if (true) { 1 is void; } return 7; }", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("fn<int> main() = if (true) 42 else (if (1 is void) 1 else 0);", Code::UnsupportedLowering, "1 is void");
	}

	TEST (BackendLowering, LabelsUnsupportedLocalBindingsAndInitializers) {
		expectUnsupported(R"(typedef<struct> S { pub int[]?[] kind, pub int value; }
fn<int> main() { S s = {[[7]], 42}; s.value = 7; return s.value; })",
		                  Code::UnsupportedLowering, "S", 2);
		expectUnsupported(R"(typedef<struct> S { pub int[]?[] kind, pub int value; }
fn<int> main() { S s := {[[7]], 42}; return s.value; })",
		                  Code::UnsupportedLowering, "S", 2);
		expectUnsupported(R"(typedef<struct> Leaf { pub int[]?[] kind; }
typedef<struct> Box { pub Leaf item; }
fn<int> main() { Box value = {{[[7]]}}; return 7; })",
		                  Code::UnsupportedLowering, "Box", 3);
		expectUnsupported("fn<int> main() { int[]?[]? kind = null; return 42; }", Code::UnsupportedLowering, "int[]?[]?");
		expectUnsupported("typedef<struct> S { pub int[]?[] kind; }\nfn<int> main() { S? value = null; return 42; }", Code::UnsupportedLowering, "S?", 2);
		expectUnsupported("fn<int> main() { int[]?[] a := [[7]]; return 42; }", Code::UnsupportedLowering, "int[]?[]");
		expectUnsupported("fn<int> main() { int[1]?[] rows := [[7, 42]]; return 42; }", Code::UnsupportedLowering, "int[1]?[]");
		expectUnsupported("fn<int> main() { int unused := helper(if (1 is void) 1 else 0); return 42; }\nfn<int> helper(int ignored) = 7;",
		                  Code::UnsupportedLowering, "1 is void");
	}

	TEST (BackendLowering, LabelsUnsupportedAssignments) {
		expectUnsupported("fn<int> main() { int a = 42; a += (if (1 is void) 1 else 0); return a; }", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("fn<int> main() { int a = 42; a = (if (1 is void) 1 else 0); a = 7; return a; }", Code::UnsupportedLowering, "1 is void");
	}

	TEST (BackendLowering, LabelsUnsupportedExpressions) {
		expectUnsupported(R"(using std::system; fn<int> main() = std::exit(7, if (1 is void) "finished" else "");)", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("pub fn<int> main() = 40 - (if (1 is void) 1 else 0);", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("pub fn<int> main() = (if (1 is void) 1 else 0) + (if (true) { return 42; } else 0);", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("pub fn<int> main() = +(if (1 is void) 1 else 0);", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("pub fn<int> main() = ~(if (1 is void) 1 else 0) ** 2;", Code::UnsupportedLowering, "1 is void");
		expectUnsupported("pub fn<int> main() = sideEffect();\nfn<int> sideEffect() { 1 is void;\nreturn 42; }", Code::UnsupportedLowering, "1 is void", 2);
	}

	TEST (BackendLowering, LabelsUnsupportedEnumPayloadFieldTypes) {
		const std::string source = "typedef<enum> Mode(pub int[] row = [1, 2]) { pub On; }\n";
		expectUnsupported(source + "fn<int> main() { Mode mode = Mode.On; mode.row; return 42; }", Code::UnsupportedLowering, "mode.row", 2);
		expectUnsupported("typedef<struct> Row { pub int[]? cells; }\ntypedef<enum> Mode(pub Row row = {[1, 2]}) { pub On; }\n"
		                  "fn<int> main() { Mode mode = Mode.On; mode.row; return 42; }",
		                  Code::UnsupportedLowering, "[1, 2]", 2);
	}

	TEST (BackendLowering, RejectsClassFieldsWhoseCombinedSizeExceedsTheTarget) {
		for (const unsigned bits : nativeTargetWidths) {
			SCOPED_TRACE(bits);
			// Each field fits in LLVM's 64-bit bit count, but all sixteen fill the target address space.
			const std::uint64_t bytes = std::uint64_t{ 1 } << (bits - 4);
			std::ostringstream  source;
			source << "using std::system; typedef<class> Large(int seed) {\n";
			for (unsigned i = 0; i < 16; ++i) source << "pub def<int<8>[" << bytes << "]> field" << i << " = unused();\n";
			source << "pub Large() : (0) {}\n}\nfn<int<8>[" << bytes << "]> unused() = std::exit(7);\n"
			       << "fn<int> main() { Large::new(); return 42; }";
			expectUnsupported(source.str(), Code::UnsupportedLowering, "Large", 1, { .sizeBits = bits });
		}
	}

	TEST (BackendLowering, LabelsUnsupportedHelperSignatures) {
		expectUnsupported("fn<int> main() = helper([[42]]);\nfn<int> helper(int[]?[] values) = 7;", Code::UnsupportedFunctionAbi, "helper", 2);
		expectUnsupported("fn<int> main() { pair(); return 42; }\nfn<int, int[]?[]> pair() = 1, [[7]];", Code::UnsupportedFunctionAbi, "pair", 2);
	}

	TEST (BackendLowering, RequiresAnEntrySelectedByTheFrontend) {
		const cloth::CheckedProgram cp_library = checkProgram("pub fn<int> main () = 42;", {}, cloth::ProgramKind::Library);
		ASSERT_EQ(cp_library.entryPoint, nullptr);
		try {
			const backend::LoweredModule lm_module(cp_library);
			FAIL() << "Expected an executable compilation request";
		} catch (const cde::ClothDiagnostic &error) {
			EXPECT_EQ(error.getCode(), Code::InvalidCompilationRequest) << error.what();
		}
	}

}
