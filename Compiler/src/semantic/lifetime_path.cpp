// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include <semantic/lifetime_path.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic::lifetime {

		const ObjectFacts &object (const Identity identity, const Path &path) {
				static const ObjectFacts OF_UNKNOWN;
				const auto               it_entry = path.objects.find(identity);
				return it_entry == path.objects.end() ? OF_UNKNOWN : it_entry->second;
		}

		namespace {
				ObjectFacts common (const ObjectFacts &left, const ObjectFacts &right) {
						ObjectFacts of_result;
						if (left.lifetime == right.lifetime) of_result.lifetime = left.lifetime;
						if (of_result.lifetime == Lifetime::Dead) {
								of_result.deletions = left.deletions;
								of_result.deletions.insert(right.deletions.begin(), right.deletions.end());
						}
						of_result.active.closed = left.active.closed && right.active.closed;
						for (const ActiveStates *side : { &left.active, &right.active }) {
								for (const Symbol *state : side->members | std::views::keys) {
										if (side == &right.active && left.active.members.contains(state)) continue;
										const Membership a = left.active.membership(state), b = right.active.membership(state);
										Membership       joined;
										if (a == b)
												joined = a;
										else if (const auto *first = std::get_if<Activation>(&a), *second = std::get_if<Activation>(&b);
										         first && second && first->selection == second->selection && first->host == second->host)
												joined = Activation{ .selection = first->selection, .host = first->host, .directOnly = first->directOnly || second->directOnly };
										of_result.active.set(state, std::move(joined));
								}
						}
						if (left.ownership && right.ownership) {
								of_result.ownership =
								    Ownership{ .list       = left.ownership->list == right.ownership->list ? left.ownership->list : 0,
										           .acquiredAt = left.ownership->acquiredAt == right.ownership->acquiredAt ? left.ownership->acquiredAt : nullptr };
						}
						if (left.allocation == right.allocation) of_result.allocation = left.allocation;
						return of_result;
				}

		}

		void unknownEffect (Path &path, bool mayChangeOwnership) {
				if (mayChangeOwnership) path.entries.clear();
				for (ObjectFacts &of_object : path.objects | std::views::values) {
						if (mayChangeOwnership) of_object.ownership.reset();
						of_object.active = {};
						if (of_object.lifetime == Lifetime::Live) of_object.lifetime = Lifetime::Unknown;
				}
		}

		bool distinctAllocations (const Identity left, const Identity right, const Path &path) {
				return left != right && object(left, path).allocation && object(right, path).allocation;
		}

		std::optional<std::size_t> Path::knownListSize (Identity list) const {
				const auto order = entries.find(list);
				if (order == entries.end()) return {};
				return order->second.size();
		}

		void joinPaths (OptionalPath &paths, const Path &other, Identity &nextIdentity) {
				if (!other.reachable) return;
				if (!paths) {
						paths = other;
						return;
				}
				const Path &left = *paths;
				Path        p_joined;
				for (const std::map<Identity, ObjectFacts>::value_type &entry : left.objects) {
						if (other.objects.contains(entry.first)) p_joined.objects.emplace(entry.first, common(entry.second, object(entry.first, other)));
				}
				for (const decltype(left.entries)::value_type &entry : left.entries) {
						const auto it_order = other.entries.find(entry.first);
						if (it_order != other.entries.end() && it_order->second == entry.second) p_joined.entries.insert(entry);
				}
				// Bindings that select the same pair on both edges still alias one another after the join.
				std::map<std::pair<Identity, Identity>, Identity> m_pairs;
				const std::function                               merge = [&] (const Handle a, Handle b) {
            Identity id_object = a.identity;
            if (id_object != b.identity) {
                const std::pair<std::map<std::pair<Identity, Identity>, Identity>::iterator, bool> it_entry =
                    m_pairs.try_emplace({ id_object, b.identity }, nextIdentity);
                if (it_entry.second) ++nextIdentity;
                id_object                   = it_entry.first->second;
                p_joined.objects[id_object] = common(object(a.identity, left), object(b.identity, other));
                // This identity selects between objects. It cannot prove distinct allocations.
                p_joined.objects[id_object].allocation = nullptr;
            }
            return Handle{ .identity = id_object,
								                                         .presence = a.presence == b.presence ? a.presence : Presence::Unknown,
								                                         .field    = a.field == b.field ? a.field : FieldOwner{} };
				};
				for (const std::map<const Token *, Handle>::value_type &entry : left.bindings) {
						const auto it_entry = other.bindings.find(entry.first);
						if (it_entry != other.bindings.end()) p_joined.bindings.emplace(entry.first, merge(entry.second, it_entry->second));
				}
				if (left.values.size() == other.values.size()) {
						for (std::size_t st_index = 0; st_index < left.values.size(); ++st_index)
								p_joined.values.push_back(merge(left.values[st_index], other.values[st_index]));
				}
				paths = std::move(p_joined);
		}

		bool equivalentAtLoopHeader (const Path &left, const Path &right, const Path &entry) {
				if (left.entries != right.entries) return false;
				// Compare alias partitions independently of the fresh numbers allocated for joins.
				std::map<Identity, Identity> forward, reverse;
				for (const Handle &handle : entry.bindings | std::views::values) {
						forward[handle.identity] = reverse[handle.identity] = handle.identity;
				}
				for (const auto &key : entry.objects | std::views::keys) {
						if (object(key, left) != object(key, right)) return false;
						forward[key] = reverse[key] = key;
				}
				if (left.bindings.size() != right.bindings.size()) return false;
				for (const auto &[token, handle] : left.bindings) {
						const auto it_entry = right.bindings.find(token);
						if (it_entry == right.bindings.end()) return false;
						const Handle a = handle, b = it_entry->second;
						if (a.presence != b.presence || a.field != b.field || object(a.identity, left) != object(b.identity, right)) return false;
						if (forward.try_emplace(a.identity, b.identity).first->second != b.identity ||
						    reverse.try_emplace(b.identity, a.identity).first->second != a.identity)
								return false;
				}
				return true;
		}

}
