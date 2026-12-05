// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <token/token.hpp>

namespace cloth {

		struct ClassDeclaration;
		struct EnumDeclaration;
		struct InterfaceDeclaration;
		struct StructDeclaration;
		struct Symbol;
		struct TypeArguments;
		struct TypeParameterDeclaration;
		enum class PrimitiveFamily;

		struct NullableSuffix {
				auto operator<=>(const NullableSuffix &) const = default;
		};

		struct ArraySuffix {
				// An absent extent denotes an open dimension. Zero is a fixed extent.
				std::optional<std::uint64_t> extent;

				bool                 operator==(const ArraySuffix &) const = default;
				std::strong_ordering operator<=>(const ArraySuffix &other) const;
		};

		struct PointerSuffix {
				bool readOnlyTarget                           = false;
				auto operator<=>(const PointerSuffix &) const = default;
		};

		struct ReferenceSuffix {
				auto operator<=>(const ReferenceSuffix &) const = default;
		};

		using TypeSuffix = std::variant<NullableSuffix, ArraySuffix, PointerSuffix, ReferenceSuffix>;
		std::string suffixSpelling (const TypeSuffix &suffix);

		struct ResolvedType {
				std::string                          name;
				const Symbol                        *declaration = nullptr;
				const TypeParameterDeclaration      *parameter   = nullptr;
				std::shared_ptr<const TypeArguments> application;
				// For an inferred function type, arguments() holds parameter types followed by result types.
				std::optional<std::size_t> functionArity;
				// Suffixes are ordered from the element outward, so int?[] differs from int[]?.
				std::vector<TypeSuffix> suffixes;
				unsigned                width = 0;
				// A symbolic leaf of a nullable or array bound selects its payload from the eventual argument.
				std::size_t projectedSuffixes = 0;
				// An override can inherit this bound while retaining its own parameter identity.
				bool inheritedSignedInteger = false;

				explicit ResolvedType (std::string name = {});
				explicit ResolvedType (Keyword keyword);
				bool                                           operator==(const ResolvedType &other) const;
				std::strong_ordering                           operator<=>(const ResolvedType &other) const;
				[[nodiscard]] const std::vector<ResolvedType> &arguments () const;

				[[nodiscard]] bool function () const {
						return functionArity.has_value() && suffixes.empty();
				}

				[[nodiscard]] std::span<const ResolvedType> functionParameters () const {
						if (!functionArity) return {};
						return std::span{ arguments() }.first(*functionArity);
				}

				[[nodiscard]] std::span<const ResolvedType> functionResults () const {
						if (!functionArity) return {};
						return std::span{ arguments() }.subspan(*functionArity);
				}

				[[nodiscard]] bool     dependent () const;
				[[nodiscard]] unsigned argumentDepth () const;
				void                   visitApplications (const std::function<void(const ResolvedType &)> &visit) const;
				[[nodiscard]] bool     nullable () const;
				[[nodiscard]] bool     array () const;

				[[nodiscard]] bool pointer () const {
						return !suffixes.empty() && std::holds_alternative<PointerSuffix>(suffixes.back());
				}

				[[nodiscard]] bool readOnlyPointer () const {
						return pointer() && std::get<PointerSuffix>(suffixes.back()).readOnlyTarget;
				}

				// Count address layers in a pointer value. Presence tags carry no target lifetime.
				[[nodiscard]] std::size_t pointerDepth () const;

				[[nodiscard]] bool reference () const {
						return !suffixes.empty() && std::holds_alternative<ReferenceSuffix>(suffixes.back());
				}

				[[nodiscard]] std::size_t borrowDepth () const {
						return reference() ? element().pointerDepth() + 1 : pointerDepth();
				}

				[[nodiscard]] bool                           addressableScalar () const;
				[[nodiscard]] bool                           borrowableGrowableArray () const;
				[[nodiscard]] bool                           borrowableFixedArray () const;
				[[nodiscard]] bool                           byteBuffer () const;
				[[nodiscard]] std::optional<std::uint64_t>   arrayExtent () const;
				[[nodiscard]] bool                           integer () const;
				[[nodiscard]] std::optional<PrimitiveFamily> primitiveFamily () const;
				[[nodiscard]] bool                           unsignedInteger () const;
				[[nodiscard]] bool                           floating () const;
				[[nodiscard]] bool                           enumeration () const;
				[[nodiscard]] bool                           classReference () const;
				[[nodiscard]] bool                           objectReference () const;
				[[nodiscard]] bool                           payloadFreeEnum () const;
				// A typed destination normalizes a present integer to zero or one. Nullable destinations preserve absence.
				[[nodiscard]] bool         convertsIntegerToBool (const ResolvedType &source) const;
				[[nodiscard]] ResolvedType element () const;
				[[nodiscard]] std::string  spelling () const;
		};

		using ResultTypes   = std::vector<ResolvedType>;
		using Substitutions = std::map<const TypeParameterDeclaration *, ResolvedType>;

		// Canonical argument lists share nested types, including repeated uses of the same parameter.
		struct TypeArguments {
				ResultTypes values;
				unsigned    depth;
				bool        dependent;
		};

		namespace semantic {
				std::string_view            unsignedIntegerSpelling ();
				const ClassDeclaration     *asClass (const Symbol *symbol);
				const InterfaceDeclaration *asInterface (const Symbol *symbol);
				const StructDeclaration    *asStruct (const Symbol *symbol);
				// Returns the declaration for an unsuffixed enum type, or nullptr.
				const EnumDeclaration *enumeration (const ResolvedType &type);
				// Arrays and nullable arrays both carry a shape.
				bool hasArrayShape (const ResolvedType &type);
				// A range or nullable range carries its checked endpoint as its single type argument.
				const ResolvedType *rangeEndpoint (const ResolvedType &type);
		}

}
