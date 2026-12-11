// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cstddef>
#include <span>
#include <variant>

#include <ast/expr/expressions.hpp>
#include <semantic/storage_path.hpp>

namespace cloth {

	BorrowTarget BorrowTarget::commonWith (const BorrowTarget &other) const {
		BorrowTarget common{ .slot = slot == other.slot ? slot : nullptr, .aggregateRoot = aggregateRoot == other.aggregateRoot ? aggregateRoot : nullptr };
		if (!common.aggregateRoot) return common;
		// Different indices can still select the same field. Different fields share only the containing struct.
		for (std::size_t i = 0; i < std::min(path.size(), other.path.size()); ++i) {
			if (path[i] == other.path[i])
				common.path.push_back(path[i]);
			else if (semantic::isIndexSegment(path[i]) && semantic::isIndexSegment(other.path[i]))
				common.path.emplace_back(UnknownIndex{});
			else
				break;
		}
		return common;
	}

	namespace semantic {

		PlaceSegment indexSegment (const Expression &index) {
			if (const auto *literal = dynamic_cast<const IntegerLiteral *>(&index)) return literal->value;
			return UnknownIndex{};
		}

		bool isIndexSegment (const PlaceSegment &segment) {
			return !std::holds_alternative<const Symbol *>(segment);
		}

		bool StoragePlace::stable () const {
			if (path.empty()) return true;
			return std::holds_alternative<const Symbol *>(path.back()) &&
			       std::ranges::none_of(path, [] (const PlaceSegment &segment) { return std::holds_alternative<UnknownIndex>(segment); });
		}

		bool StoragePlace::indexed () const {
			return std::ranges::any_of(path, isIndexSegment);
		}

		bool StoragePlace::covers (const StoragePlace &proof, bool descendantsOnly) const {
			if (root != proof.root || dereferences > proof.dereferences || path.size() > proof.path.size() ||
			    (descendantsOnly && dereferences == proof.dereferences && path.size() == proof.path.size()))
				return false;
			// The guard captured a particular cell even when its index was computed.
			if (proof.fact == PlaceFact::GuardedPresence) return overlappingPaths(path, proof.path);
			return std::equal(path.begin(), path.end(), proof.path.begin(), [] (const PlaceSegment &write, const PlaceSegment &read) {
				return write == read || (std::holds_alternative<UnknownIndex>(write) && isIndexSegment(read));
			});
		}

		// The shorter path can name a containing row or struct, and a computed index can alias a literal index on either side.
		bool overlappingPaths (std::span<const PlaceSegment> left, std::span<const PlaceSegment> right) {
			const std::size_t count = std::min(left.size(), right.size());
			for (std::size_t i = 0; i < count; ++i) {
				if (left[i] == right[i]) continue;
				if (!isIndexSegment(left[i]) || !isIndexSegment(right[i])) return false;
				if (!std::holds_alternative<UnknownIndex>(left[i]) && !std::holds_alternative<UnknownIndex>(right[i])) return false;
			}
			return true;
		}

	}

}
