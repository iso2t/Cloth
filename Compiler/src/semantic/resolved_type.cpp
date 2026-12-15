// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/interface_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/type/type_parameters.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth {

	std::strong_ordering ArraySuffix::operator<=>(const ArraySuffix &other) const {
		if (extent == other.extent) return std::strong_ordering::equal;
		// Type maps determine specialization and diagnostic traversal order. In the lexical
		// order of bracketed extents, [10] precedes [1] and every fixed extent precedes [].
		if (!extent || !other.extent) return other.extent.has_value() <=> extent.has_value();
		const auto decimalDigits = [] (std::uint64_t value) {
			unsigned count = 1;
			while (value >= 10) {
				value /= 10;
				++count;
			}
			return count;
		};
		std::uint64_t  left = *extent, right = *other.extent;
		const unsigned leftDigits = decimalDigits(left), rightDigits = decimalDigits(right);
		for (unsigned i = leftDigits; i > rightDigits; --i) left /= 10;
		for (unsigned i = rightDigits; i > leftDigits; --i) right /= 10;
		if (const auto prefix = left <=> right; prefix != 0) return prefix;
		return rightDigits <=> leftDigits;
	}

	std::string suffixSpelling (const TypeSuffix &suffix) {
		if (const auto *pointer = std::get_if<PointerSuffix>(&suffix))
			return pointer->readOnlyTarget ? std::format(" {}{}", toString(KConst), toString(OMul)) : std::string(toString(OMul));
		if (std::holds_alternative<ReferenceSuffix>(suffix)) return std::string(toString(OAmpersand));
		if (std::holds_alternative<NullableSuffix>(suffix)) return std::string(toString(OQuestion));
		const auto &extent = std::get<ArraySuffix>(suffix).extent;
		std::string spelling(toString(OBracketOpen));
		if (extent) spelling += std::to_string(*extent);
		spelling += toString(OBracketClose);
		return spelling;
	}

	ResolvedType::ResolvedType (const Keyword keyword) : ResolvedType(std::string(toString(keyword))) {
	}

	ResolvedType::ResolvedType (std::string name) : name(std::move(name)) {
		if (this->name == toString(KInteger) || this->name == semantic::unsignedIntegerSpelling() || this->name == toString(KFloat)) {
			width = 32;
		}
	}

	std::strong_ordering ResolvedType::operator<=>(const ResolvedType &other) const {
		if (const std::strong_ordering so_decl = std::compare_three_way{}(declaration, other.declaration); so_decl != 0) return so_decl;
		if (const std::strong_ordering so_param = std::compare_three_way{}(parameter, other.parameter); so_param != 0) return so_param;
		if (const std::strong_ordering so_head = std::tie(name, width, suffixes, projectedSuffixes, functionArity) <=>
		                                         std::tie(other.name, other.width, other.suffixes, other.projectedSuffixes, other.functionArity);
		    so_head != 0)
			return so_head;
		return application == other.application ? std::strong_ordering::equal : arguments() <=> other.arguments();
	}

	bool ResolvedType::operator==(const ResolvedType &other) const {
		return *this <=> other == 0;
	}

	const ResultTypes &ResolvedType::arguments () const {
		static constexpr ResultTypes V_EMPTY;
		return application ? application->values : V_EMPTY;
	}

	bool ResolvedType::dependent () const {
		return parameter || (application && application->dependent);
	}

	unsigned ResolvedType::argumentDepth () const {
		return application ? application->depth : 0;
	}

	void ResolvedType::visitApplications (const std::function<void(const ResolvedType &)> &visit) const {
		std::set<ResolvedType>                          s_seen;
		const std::function<void(const ResolvedType &)> walk = [&] (const ResolvedType &type) {
			if (!type.application || !s_seen.insert(type).second) return;
			for (const ResolvedType &rt_argument : type.arguments()) walk(rt_argument);
			visit(type);
		};
		walk(*this);
	}

	bool ResolvedType::nullable () const {
		return !suffixes.empty() && std::holds_alternative<NullableSuffix>(suffixes.back());
	}

	bool ResolvedType::array () const {
		return !suffixes.empty() && std::holds_alternative<ArraySuffix>(suffixes.back());
	}

	std::size_t ResolvedType::pointerDepth () const {
		auto        layer = suffixes.rbegin();
		std::size_t depth = 0;
		while (layer != suffixes.rend()) {
			if (std::holds_alternative<NullableSuffix>(*layer)) ++layer;
			if (layer == suffixes.rend() || !std::holds_alternative<PointerSuffix>(*layer)) break;
			++depth;
			++layer;
		}
		return depth;
	}

	bool ResolvedType::addressableScalar () const {
		if (nullable()) return element().addressableScalar();
		return !parameter && (integer() || floating() || *this == ResolvedType(KBoolean) || *this == ResolvedType(KCharacter) || classReference());
	}

	namespace {
		bool borrowableArrayElement (const ResolvedType &cell) {
			return cell.addressableScalar() || (cell.suffixes.empty() && semantic::asStruct(cell.declaration));
		}
	}

	bool ResolvedType::borrowableGrowableArray () const {
		if (nullable()) return element().borrowableGrowableArray();
		return array() && !arrayExtent() && borrowableArrayElement(element());
	}

	bool ResolvedType::borrowableFixedArray () const {
		if (!arrayExtent()) return false;
		ResolvedType cell = element();
		if (!cell.array()) return borrowableArrayElement(cell);
		// A multidimensional borrow must reach a scalar through fixed-size rows.
		while (cell.arrayExtent()) cell.suffixes.pop_back();
		return cell.addressableScalar();
	}

	bool ResolvedType::byteBuffer () const {
		if (suffixes.size() != 1 || !array() || arrayExtent() || width != 8 || parameter) return false;
		return element().unsignedInteger();
	}

	std::optional<std::uint64_t> ResolvedType::arrayExtent () const {
		if (!array()) return {};
		return std::get<ArraySuffix>(suffixes.back()).extent;
	}

	std::size_t ResolvedType::arrayRank () const {
		std::size_t rank = 0;
		for (auto suffix = suffixes.rbegin(); suffix != suffixes.rend(); ++suffix) {
			if (std::holds_alternative<ArraySuffix>(*suffix))
				++rank;
			else if (!std::holds_alternative<NullableSuffix>(*suffix))
				break;
		}
		return rank;
	}

	std::optional<PrimitiveFamily> ResolvedType::primitiveFamily () const {
		if (!suffixes.empty()) return {};
		if (const auto *bound = widthBound()) return bound->kind == NumericWidthBound::Kind::Float ? PrimitiveFamily::Float : PrimitiveFamily::Integer;
		if (parameter) return parameter->primitiveSelf;
		if (declaration) return {};
		if (name == toString(KString)) return PrimitiveFamily::String;
		if (name == toString(KCharacter)) return PrimitiveFamily::Char;
		if (name == toString(KBoolean)) return PrimitiveFamily::Bool;
		if (name == toString(KFloat)) return PrimitiveFamily::Float;
		if (name == toString(KInteger) || name == semantic::unsignedIntegerSpelling() || name == toString(KUsize) || name == toString(KIsize))
			return PrimitiveFamily::Integer;
		return {};
	}

	bool ResolvedType::integer () const {
		return primitiveFamily() == PrimitiveFamily::Integer;
	}

	bool ResolvedType::floating () const {
		return primitiveFamily() == PrimitiveFamily::Float;
	}

	bool ResolvedType::enumeration () const {
		return semantic::enumeration(*this) != nullptr;
	}

	bool ResolvedType::classReference () const {
		return suffixes.empty() && semantic::asClass(declaration);
	}

	bool ResolvedType::objectReference () const {
		return suffixes.empty() && (semantic::asClass(declaration) || semantic::asInterface(declaration));
	}

	bool ResolvedType::payloadFreeEnum () const {
		const EnumDeclaration *ed_enum = semantic::enumeration(*this);
		return ed_enum && ed_enum->fields.empty();
	}

	const NumericWidthBound *ResolvedType::widthBound () const {
		if (!parameter) return nullptr;
		return inheritedWidthBound ? inheritedWidthBound : parameter->widthBound();
	}

	bool ResolvedType::unsignedInteger () const {
		if (!suffixes.empty()) return false;
		if (const auto *bound = widthBound()) return bound->kind == NumericWidthBound::Kind::UnsignedInteger;
		return name == semantic::unsignedIntegerSpelling() || name == toString(KUsize);
	}

	bool ResolvedType::convertsIntegerToBool (const ResolvedType &source) const {
		if (name != toString(KBoolean)) return false;
		if (suffixes.empty()) return source.integer();
		return suffixes.size() == 1 && nullable() && (source.nullable() ? source.element().integer() : source.integer());
	}

	ResolvedType ResolvedType::element () const {
		ResolvedType rt_element = *this;
		rt_element.suffixes.pop_back();
		return rt_element;
	}

	std::string ResolvedType::spelling () const {
		constexpr std::size_t      ST_MAX_BYTES = 4096;
		constexpr std::string_view S_ELLIPSIS   = "…";
		std::string                s_result;
		bool                       b_truncated = false;
		const std::function        append      = [&] (const std::string_view part) {
			if (b_truncated) return;
			const std::size_t st_left = ST_MAX_BYTES - s_result.size();
			s_result.append(part.substr(0, st_left));
			if (part.size() <= st_left) return;
			std::size_t st_end = ST_MAX_BYTES - S_ELLIPSIS.size();
			while (st_end && (static_cast<unsigned char>(s_result[st_end]) & 0xc0) == 0x80) --st_end;
			s_result.resize(st_end);
			s_result += S_ELLIPSIS;
			b_truncated = true;
		};
		const std::function<void(const ResolvedType &)> write = [&] (const ResolvedType &type) {
			const auto firstPointer =
			    std::ranges::find_if(type.suffixes, [] (const TypeSuffix &suffix) { return std::holds_alternative<PointerSuffix>(suffix); });
			if (firstPointer != type.suffixes.end() && std::get<PointerSuffix>(*firstPointer).readOnlyTarget) {
				append(toString(KConst));
				append(" ");
			}
			if (type.parameter)
				append(type.parameter->name.getLexeme());
			else if (type.declaration)
				append(type.declaration->name.getLexeme());
			else
				append(type.name);
			if (type.width && type.width != 32) append(std::format("{}{}{}", toString(OLess), type.width, toString(OGreater)));
			const auto writeList = [&] (std::span<const ResolvedType> types, Operator open, Operator close) {
				append(toString(open));
				for (const ResolvedType &rt_argument : types) {
					if (b_truncated) return;
					if (&rt_argument != &types.front()) {
						append(toString(OComma));
						append(" ");
					}
					write(rt_argument);
				}
				append(toString(close));
			};
			if (type.functionArity) {
				if (!type.functionResults().empty()) writeList(type.functionResults(), OLess, OGreater);
				writeList(type.functionParameters(), OParenOpen, OParenClose);
			} else if (!type.arguments().empty())
				writeList(type.arguments(), OLess, OGreater);
			// Source syntax lists dimensions outermost first and keeps each nullable marker in place.
			auto extent = type.suffixes.rbegin();
			for (auto it = type.suffixes.begin(); it != type.suffixes.end(); ++it) {
				if (b_truncated) return;
				if (it == firstPointer) {
					append(toString(OMul));
				} else if (std::holds_alternative<ArraySuffix>(*it)) {
					while (!std::holds_alternative<ArraySuffix>(*extent)) ++extent;
					append(suffixSpelling(*extent++));
				} else
					append(suffixSpelling(*it));
			}
		};
		write(*this);
		return s_result;
	}

	namespace semantic {

		std::string_view unsignedIntegerSpelling () {
			static const std::string S_UNSIGNED_INTEGER = toStringMulti({ KUnsigned, KInteger });
			return S_UNSIGNED_INTEGER;
		}

		const StructDeclaration *asStruct (const Symbol *symbol) {
			if (!symbol || symbol->kind != SymbolKind::Type) return nullptr;
			return dynamic_cast<const StructDeclaration *>(std::get<const TypeDeclaration *>(symbol->declaration));
		}

		const EnumDeclaration *enumeration (const ResolvedType &type) {
			return type.declaration && type.suffixes.empty() ?
			           dynamic_cast<const EnumDeclaration *>(std::get<const TypeDeclaration *>(type.declaration->declaration)) :
			           nullptr;
		}

		const InterfaceDeclaration *asInterface (const Symbol *symbol) {
			if (!symbol || symbol->kind != SymbolKind::Type) {
				return nullptr;
			}
			return dynamic_cast<const InterfaceDeclaration *>(std::get<const TypeDeclaration *>(symbol->declaration));
		}

		const ClassDeclaration *asClass (const Symbol *symbol) {
			if (!symbol || symbol->kind != SymbolKind::Type) {
				return nullptr;
			}
			return dynamic_cast<const ClassDeclaration *>(std::get<const TypeDeclaration *>(symbol->declaration));
		}

	}

}
