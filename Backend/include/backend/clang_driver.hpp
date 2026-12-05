// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <filesystem>
#include <vector>

namespace backend::detail {
		// Arguments are passed directly to the driver. It inherits stderr for C diagnostics.
		void runClang (const std::vector<std::filesystem::path> &arguments);
}
