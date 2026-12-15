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

	// Both extents fit a 32-bit usize. The int elements together exceed a 64-bit address space.
	const std::string oversizedArray = "int[0xffffffff][0xffffffff]?";
	const std::string oversizedEnum  = "typedef<enum> Mode(pub " + oversizedArray + " values = null) { pub On; }";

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

	// Reading the field requires its native layout, even when the result is discarded.
	void expectUnsupportedPayload (const std::string &source, std::size_t line = 1) {
		expectUnsupported(source + "\n" + oversizedEnum, Code::UnsupportedLowering, "Mode.On.values", line);
	}

	TEST (BackendLowering, LabelsUnsupportedStatementsInSourceOrder) {
		expectUnsupportedPayload("pub fn<int> main() { Mode.On.values; return 42; }");
		expectUnsupportedPayload("fn<int> main() { int a := 42; Mode.On.values; return a; }");
	}

	TEST (BackendLowering, SkipsStatementsAfterControlTransfers) {
		const std::string skipped =
		    "fn<int> main() { touch(); return 42; } fn<void> touch() { return; other(); } fn other() { Mode.On.values; }\n" + oversizedEnum;
		for (const char *source : {
		         "using std::system; fn<int> main() { def stop := std::exit(7); return 42; }",
		         "using std::system; pub fn<int> main() { return 42; std::exit(1); }",
		         "pub fn<int> main() { return 42; return 7; }",
		         "fn<int> main() { return 42; int a := 7; }",
		         "fn<int> main() { int a = 42; return a; a = 7; }",
		         skipped.c_str(),
		         "using std::system; fn<int> main() { if (true) { return 42; std::exit(1); } else { return 7; } }",
		         "using std::system; fn<int> main() { if (false) { return 42; } else { return 7; } std::exit(1); }",
		         "fn<int> main() { while (true) {} return 7; }",
		         "fn<int> main() { do {} while (true); return 7; }",
		         "using std::system; fn<int> main() { while (true) { break; std::exit(1); } return 7; }",
		         "fn<int> main() { do { continue; return 7; } while (false); return 42; }",
		     }) {
			SCOPED_TRACE(source);
			const backend::LoweredModule module(checkProgram(source, {}, cloth::ProgramKind::Executable, backend::test::STANDARD_LIBRARY));
			EXPECT_NO_THROW(module.verify());
		}
	}

	TEST (BackendLowering, LabelsUnsupportedConditionalArmExpressions) {
		expectUnsupportedPayload("fn<int> main() { if (true) { Mode.On.values; } return 7; }");
		expectUnsupportedPayload("fn<int> main() = if (true) 42 else (if (Mode.On.values == null) 1 else 0);");
	}

	TEST (BackendLowering, RepresentsGrowableArraysWithNullableRows) {
		for (const char *source : {
		         "typedef<struct> S { pub int[]?[] rows; pub int value; } fn<int> main() { S s = {[[7]], 42}; s.value = 7; return s.value; }",
		         "typedef<struct> Leaf { pub int[]?[] rows; } typedef<struct> Box { pub Leaf item; } fn<int> main() { Box b := {{[[7]]}}; return 42; }",
		         "typedef<struct> S { pub int[]?[] rows; } fn<int> main() { S? value = null; return 42; }",
		         "fn<int> main() { pair(); return 42; } fn<int, int[]?[]> pair() = 1, [[7]];",
		     }) {
			SCOPED_TRACE(source);
			const backend::LoweredModule module(checkProgram(source));
			EXPECT_NO_THROW(module.verify());
		}
	}

	TEST (BackendLowering, LabelsUnsupportedLocalBindingsAndInitializers) {
		expectUnsupported("fn<int> main() { " + oversizedArray + " values = null; return 7; }", Code::UnsupportedLowering, oversizedArray);
		expectUnsupportedPayload("fn<int> main() { int unused := helper(if (Mode.On.values == null) 1 else 0); return 42; }\nfn<int> helper(int ignored) = 7;");
	}

	TEST (BackendLowering, LabelsUnsupportedAssignments) {
		expectUnsupportedPayload("fn<int> main() { int a = 42; a += (if (Mode.On.values == null) 1 else 0); return a; }");
		expectUnsupportedPayload("fn<int> main() { int a = 42; a = (if (Mode.On.values == null) 1 else 0); a = 7; return a; }");
	}

	TEST (BackendLowering, LabelsUnsupportedExpressions) {
		expectUnsupportedPayload(R"(using std::system; fn<int> main() = std::exit(7, if (Mode.On.values == null) "finished" else "");)");
		expectUnsupportedPayload("pub fn<int> main() = 40 - (if (Mode.On.values == null) 1 else 0);");
		expectUnsupportedPayload("pub fn<int> main() = (if (Mode.On.values == null) 1 else 0) + (if (true) { return 42; } else 0);");
		expectUnsupportedPayload("pub fn<int> main() = +(if (Mode.On.values == null) 1 else 0);");
		expectUnsupportedPayload("pub fn<int> main() = ~(if (Mode.On.values == null) 1 else 0) ** 2;");
		expectUnsupportedPayload("pub fn<int> main() = sideEffect();\nfn<int> sideEffect() { Mode.On.values;\nreturn 42; }", 2);
	}

	TEST (BackendLowering, LabelsUnsupportedEnumPayloadFieldTypes) {
		expectUnsupported(oversizedEnum + "\nfn<int> main() { Mode mode = Mode.On; mode.values; return 42; }", Code::UnsupportedLowering, "mode.values", 2);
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
		expectUnsupported("fn<int> main() = helper(null);\nfn<int> helper(" + oversizedArray + " values) = 7;", Code::UnsupportedFunctionAbi, "helper", 2);
		expectUnsupported("fn<int> main() { pair(); return 42; }\nfn<int, " + oversizedArray + "> pair() = 1, null;", Code::UnsupportedFunctionAbi, "pair", 2);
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
