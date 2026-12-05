// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <backend/backend.hpp>

#include <llvm-c/Types.h>

namespace backend::detail {

		void lowerProgram (const cloth::CheckedProgram &program, LLVMModuleRef module, const CInputs &inputs);

}
