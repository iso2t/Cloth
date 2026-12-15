// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <utility>

#include <file/source_file.hpp>
#include <lexer/lexer.hpp>
#include <llvm-c/Core.h>
#include <llvm/Config/llvm-config.h>
#include <parser/parser.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>

namespace backend::test {

	inline bool isBranch (LLVMValueRef instruction) {
#if LLVM_VERSION_MAJOR >= 23
		return LLVMIsACondBrInst(instruction) || LLVMIsAUncondBrInst(instruction);
#else
		return LLVMIsABranchInst(instruction) != nullptr;
#endif
	}

	inline const std::filesystem::path STANDARD_LIBRARY = std::filesystem::path(__FILE__).parent_path() / "../../../../Stdlib/StandardLibrary/src";

// The native backend can switch pointer widths only on x86.
#if defined(__i386__) || defined(__x86_64__)
	inline constexpr std::array nativeTargetWidths{ 32u, 64u };
#else
	inline constexpr std::array nativeTargetWidths{ cloth::TargetLayout{}.sizeBits };
#endif

	inline cloth::CheckedProgram checkProgram (std::string source, cloth::TargetLayout layout = {}, cloth::ProgramKind kind = cloth::ProgramKind::Executable,
	                                           const std::filesystem::path &library = {}) {
		cloth::Lexer l_lexer{ cloth::SourceFile("entry.co", std::move(source)) };
		return cloth::CheckedProgram(cloth::SymbolTable(cloth::Parser(l_lexer).parse()), layout, library, kind);
	}

	inline auto entryLocalTypes (const cloth::CheckedProgram &program) {
		decltype(program.localTypes) locals;
		const auto *source = program.units.front()->getSourceUnit().getSource();
		for (const auto &[name, type] : program.localTypes)
			if (name->getSpan().source.get() == source) locals.emplace(name, type);
		return locals;
	}

}
