// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <span>
#include <vector>

namespace cloth {
	struct CInteropBody;
	struct ResolvedType;
	struct Symbol;

	enum class CInteropType { Bool, Usize, Int8, Uint8, Int16, Uint16, Int32, Uint32, Int64, Uint64, Float32, Float64, ByteBuffer };

	struct CInteropSignature {
		std::vector<CInteropType> parameters;
		// An absent result denotes void. Only read-only parameters can be byte buffers.
		std::optional<CInteropType> result;

		[[nodiscard]] bool uses (CInteropType type) const;
	};

	namespace semantic {
		CInteropSignature checkCInteropBinding (const Symbol &function, const CInteropBody &binding, std::span<const ResolvedType> parameters,
		                                        std::span<const ResolvedType> results);
	}
}
