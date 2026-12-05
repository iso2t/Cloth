// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <compare>
#include <cstddef>
#include <span>
#include <variant>
#include <vector>

#include <token/numeric_literals.hpp>

namespace cloth {

		struct Expression;
		struct Symbol;
		class Token;

		struct UnknownIndex {
				auto operator<=>(const UnknownIndex &) const = default;
		};

		// An index is either a normalized literal magnitude or an unknown element of the array.
		using PlaceSegment = std::variant<const Symbol *, UnknownIndex, IntegerValue>;

		struct BorrowTarget {
				const Token *slot = nullptr;
				// A local struct or fixed array owns the fields and cells in this path.
				const Token              *aggregateRoot                           = nullptr;
				std::vector<PlaceSegment> path                                    = {};
				auto                      operator<=>(const BorrowTarget &) const = default;

				[[nodiscard]] BorrowTarget commonWith (const BorrowTarget &other) const;
		};

		namespace semantic {

				enum class PlaceFact { Presence, CurrentShape, RetainedShape, RepresentedType, ConstrainedValue, PointerTarget, PointerRegion };

				struct StoragePlace {
						const Token              *root;
						std::size_t               dereferences                            = 0;
						std::vector<PlaceSegment> path                                    = {};
						PlaceFact                 fact                                    = PlaceFact::Presence;
						std::strong_ordering      operator<=>(const StoragePlace &) const = default;
						[[nodiscard]] bool        stable () const;
						[[nodiscard]] bool        indexed () const;
						// A write with an unknown index covers facts for any cell at that position.
						[[nodiscard]] bool covers (const StoragePlace &proof, bool descendantsOnly = false) const;
				};

				PlaceSegment indexSegment (const Expression &index);
				bool         isIndexSegment (const PlaceSegment &segment);
				// Either path may be a containing aggregate or have an unknown index.
				bool overlappingPaths (std::span<const PlaceSegment> left, std::span<const PlaceSegment> right);

		}

}
