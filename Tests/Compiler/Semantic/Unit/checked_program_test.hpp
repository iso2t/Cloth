// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <filesystem>
#include <gtest/gtest.h>

#include <cde/cloth_diagnostic.hpp>
#include <lexer/lexer.hpp>
#include <parser/parser.hpp>
#include <semantic/checked_program.hpp>

namespace cloth::test {

	inline const std::filesystem::path STANDARD_LIBRARY = std::filesystem::path(__FILE__).parent_path() / "../../../../Stdlib/StandardLibrary/src";

	inline CheckedProgram checkSource (const std::string &source, TargetLayout layout = {}, const std::filesystem::path &library = {}) {
		Lexer lexer{ SourceFile("entry.co", source) };
		return CheckedProgram(SymbolTable(Parser(lexer).parse()), layout, library);
	}

	inline void expectError (const std::string &source, cde::DiagnosticCode code, const std::filesystem::path &library = {}) {
		SCOPED_TRACE(source);
		try {
			checkSource(source, {}, library);
			FAIL() << "Expected a semantic diagnostic";
		} catch (const cde::ClothDiagnostic &error) {
			EXPECT_EQ(error.getCode(), code) << error.what();
			ASSERT_FALSE(error.getSourceLabels().empty());
			EXPECT_NE(error.getSourceLabels().front().span.source, nullptr);
		}
	}

	inline const Expression &bodyExpression (const Symbol &symbol) {
		const CallableSignature &cs_function = *std::get<const CallableSignature *>(symbol.declaration);
		return *std::get<ExpressionBody>(cs_function.executableBody()->value).expression;
	}

}
