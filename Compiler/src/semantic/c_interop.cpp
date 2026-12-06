// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include <ast/decl/declarations.hpp>
#include <semantic/c_interop.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth {
	bool CInteropSignature::uses (const CInteropType type) const {
		return result == type || std::ranges::find(parameters, type) != parameters.end();
	}
}

namespace cloth::semantic {
	namespace {
		std::optional<CInteropType> classifyCInteropType (const ResolvedType &type) {
			if (type.parameter || type.declaration) return {};
			if (type.byteBuffer()) return CInteropType::ByteBuffer;
			if (!type.suffixes.empty()) return {};
			if (type == ResolvedType(KBoolean)) return CInteropType::Bool;
			if (type == ResolvedType(KUsize)) return CInteropType::Usize;
			if (type.name == toString(KFloat)) {
				if (type.width == 32) return CInteropType::Float32;
				if (type.width == 64) return CInteropType::Float64;
				return {};
			}
			const bool isUnsigned = type.name == unsignedIntegerSpelling();
			if (isUnsigned || type.name == toString(KInteger)) {
				switch (type.width) {
					case 8:
						return isUnsigned ? CInteropType::Uint8 : CInteropType::Int8;
					case 16:
						return isUnsigned ? CInteropType::Uint16 : CInteropType::Int16;
					case 32:
						return isUnsigned ? CInteropType::Uint32 : CInteropType::Int32;
					case 64:
						return isUnsigned ? CInteropType::Uint64 : CInteropType::Int64;
				}
			}
			return {};
		}
	}

	CInteropSignature checkCInteropBinding (const Symbol &function, const CInteropBody &binding, std::span<const ResolvedType> parameters,
	                                        std::span<const ResolvedType> results) {
		if (const auto name = binding.symbolName()) {
			constexpr std::string_view letters = "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
			if (name->empty() || letters.find(name->front()) == letters.npos ||
			    name->find_first_not_of("_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != name->npos)
				fail(Code::InvalidCBinding, binding.implementation.getSpan(), "Expected a C function identifier");
		}
		const auto &declarations = callable(function)->parameters;
		if (typeParameters(function) || std::ranges::any_of(declarations, [] (const auto &p) { return p.defaultValue != nullptr; }))
			fail(Code::InvalidCBinding, function.name.getSpan(), "A C binding requires a concrete function with required parameters");

		CInteropSignature signature;
		signature.parameters.reserve(parameters.size());
		for (std::size_t i = 0; i < parameters.size(); ++i) {
			const auto type = classifyCInteropType(parameters[i]);
			if (!type || (type == CInteropType::ByteBuffer && declarations[i].isMutable()))
				fail(Code::InvalidCBinding, declarations[i].span,
				     "C parameters require a supported scalar or a read-only byte buffer declared 'final unsigned int<8>[]'");
			signature.parameters.push_back(*type);
		}
		if (!results.empty()) {
			signature.result = classifyCInteropType(results.front());
			if (results.size() != 1 || !signature.result || signature.result == CInteropType::ByteBuffer)
				fail(Code::InvalidCBinding, function.name.getSpan(), "A C binding returns one supported scalar or void");
		}
		return signature;
	}
}
