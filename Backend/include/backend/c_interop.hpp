// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <backend/backend.hpp>

namespace backend::detail {
		struct ModuleFunctions;
		void compileCInterop (const cloth::CheckedProgram &program, const CInputs &inputs, const std::string &triple, const ModuleFunctions *functions);
}
