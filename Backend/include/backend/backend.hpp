// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cloth {
		struct CheckedProgram;
}

namespace backend {

		enum class EmitKind { Object, Assembly, LlvmIr };

		struct CInputs {
				std::vector<std::filesystem::path> includeDirectories;
				std::vector<std::filesystem::path> sources;
		};

		void checkCInterop (const cloth::CheckedProgram &program, const CInputs &inputs);

		// The canonical LLVM triple written into modules and reported by --print-target.
		[[nodiscard]] std::string toolchainTriple (unsigned sizeBits);

		// Returns the requested output bytes for a checked executable or named library. An explicit LLVM triple must match its layout.
		// An empty triple selects the Cloth toolchain at the checked pointer width.
		[[nodiscard]] std::vector<std::byte> emit (const cloth::CheckedProgram &program, EmitKind kind, std::string_view targetTriple = {},
		                                           const CInputs &inputs = {});
		[[nodiscard]] std::vector<std::byte> emitObject (const cloth::CheckedProgram &program, std::string_view targetTriple = {});

}
