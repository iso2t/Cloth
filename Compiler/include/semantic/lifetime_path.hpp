// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

#include <semantic/resolved_type.hpp>

namespace cloth {
	struct CallExpression;
	struct Expression;
	struct Symbol;
	class Token;
}

namespace cloth::semantic::lifetime {

	// Identity zero denotes a value without a tracked object.
	using Identity = std::size_t;

	enum class Presence { Unknown, Present, Absent };

	struct FieldOwner {
		Identity identity                             = 0;
		bool     directSelf                           = false;
		bool     operator==(const FieldOwner &) const = default;
	};

	struct Handle {
		Identity identity = 0;
		Presence presence = Presence::Unknown;
		// The owner of a field place, or the owner designated by a pointer to that field.
		FieldOwner field                            = {};
		bool       operator==(const Handle &) const = default;
	};

	using Values = std::vector<Handle>;
	enum class Lifetime { Unknown, Live, Dead, Destroying };

	struct Inactive {
		bool operator==(const Inactive &) const = default;
	};

	struct Activation {
		const Symbol *selection;
		ResolvedType  host;
		bool          directOnly                           = false;
		bool          operator==(const Activation &) const = default;
	};

	using Membership = std::variant<std::monostate, Inactive, Activation>;

	struct ActiveStates {
		// Fresh objects have a closed set. On an incoming parameter, unlisted states are unknown.
		bool                                 closed = false;
		std::map<const Symbol *, Membership> members;
		bool                                 operator==(const ActiveStates &) const = default;

		Membership membership (const Symbol *state) const {
			const auto found = members.find(state);
			return found != members.end() ? found->second : closed ? Membership{ Inactive{} } : Membership{};
		}

		void set (const Symbol *state, Membership fact) {
			if (closed ? std::holds_alternative<Inactive>(fact) : std::holds_alternative<std::monostate>(fact))
				members.erase(state);
			else
				members.insert_or_assign(state, std::move(fact));
		}
	};

	struct Ownership {
		Identity          list;
		const Expression *acquiredAt;
		bool              operator==(const Ownership &) const = default;
	};

	struct ObjectFacts {
		Lifetime                 lifetime = Lifetime::Unknown;
		std::set<const Token *>  deletions;
		ActiveStates             active;
		std::optional<Ownership> ownership;
		const Symbol            *allocation                            = nullptr;
		bool                     operator==(const ObjectFacts &) const = default;
	};

	struct Path {
		std::map<const Token *, Handle> bindings;
		// A move or free on any incoming path prevents another use of that binding.
		std::map<const Token *, std::set<const CallExpression *>> consumedOwners;
		std::map<Identity, ObjectFacts>                           objects;
		// An absent order means the entries are unknown. An empty order proves the list is empty.
		std::map<Identity, std::vector<Identity>> entries;
		Values                                    values;
		bool                                      reachable = true;

		[[nodiscard]] std::optional<std::size_t> knownListSize (Identity list) const;
	};

	using OptionalPath = std::optional<Path>;

	const ObjectFacts &object (Identity identity, const Path &path);
	bool               distinctAllocations (Identity left, Identity right, const Path &path);
	void               unknownEffect (Path &path, bool mayChangeOwnership = true);
	void               joinPaths (OptionalPath &paths, const Path &other, Identity &nextIdentity);
	bool               equivalentAtLoopHeader (const Path &left, const Path &right, const Path &entry);

}
