// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace cloth {

		struct NativeModules {
				std::string                                  name;
				std::map<std::string, std::filesystem::path> imports;
				bool                                         recordExternInterfaces = false;
				// Empty owner denotes the entry being compiled. Other owners are --extern module names.
				std::map<std::string, std::map<std::string, std::filesystem::path>> sourceImports = {};
		};

}
