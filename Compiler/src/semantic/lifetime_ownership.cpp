// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/objects/Ownership.rst

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expressions.hpp>
#include <diagnostics.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/lifetime_checker.hpp>
#include <semantic/lifetime_path.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic::lifetime {

		OwningListMethods::OwningListMethods (const Analyzer &analyzer, const Symbol *listType) : owner(listType) {
				if (!owner) return;
				const ResultTypes v_element = analyzer.ownerType(*owner).arguments();
				const ResultTypes v_index{ ResolvedType(KUsize) };
				if (v_element.size() != 1) return;
				for (const std::vector<Symbol> &v_group : owner->members | std::views::values) {
						for (const Symbol &sym_member : v_group) {
								if ((sym_member.kind != SymbolKind::Method && sym_member.kind != SymbolKind::Operator) || typeParameters(sym_member) ||
								    std::ranges::any_of(callable(sym_member)->parameters, &ParameterDeclaration::isOptional))
										continue;
								const DeclarationInfo &di_member = analyzer.declarations.at(&sym_member);
								const bool             b_read    = di_member.parameters == v_index && di_member.returns == v_element;
								if (sym_member.kind == SymbolKind::Operator) {
										if (sym_member.name.getOperator() == OIndexRead && b_read) operations.emplace(&sym_member, ListOperation::Get);
										if (sym_member.name.getOperator() == OForeach && di_member.parameters.empty() && di_member.returns.size() == 1 &&
										    di_member.returns.front().arguments() == v_element)
												operations.emplace(&sym_member, ListOperation::Foreach);
										continue;
								}
								const std::string                 &s_name       = sym_member.name.getNameKey();
								const std::optional<ArrayMutation> opt_mutation = arrayMutationNamed(s_name);
								if (s_name == "get" && b_read)
										operations.emplace(&sym_member, ListOperation::Get);
								else if (s_name == provider::S_SIZE && di_member.parameters.empty() && di_member.returns == v_index)
										operations.emplace(&sym_member, ListOperation::Size);
								else if (opt_mutation == ArrayMutation::Append && di_member.parameters == v_element && di_member.returns.empty())
										operations.emplace(&sym_member, ListOperation::Append);
								else if (opt_mutation == ArrayMutation::RemoveAt && b_read)
										operations.emplace(&sym_member, ListOperation::Remove);
								else if (opt_mutation == ArrayMutation::Clear && di_member.parameters.empty() && di_member.returns.empty())
										operations.emplace(&sym_member, ListOperation::Clear);
						}
				}
		}

		std::optional<ListOperation> OwningListMethods::lookup (const Symbol *method) const {
				const auto found = operations.find(method);
				return found == operations.end() ? std::nullopt : std::optional{ found->second };
		}

		namespace {
				void ownershipError (const std::string &message, const Expression &operation, const Expression *acquiredAt) {
						std::vector<cde::SourceLabel> v_labels{ { .span = operation.getSpan(), .text = "invalid ownership operation" } };
						if (acquiredAt) v_labels.push_back({ .span = acquiredAt->getSpan(), .text = "ownership acquired here" });
						throw cde::ClothDiagnostic(Code::InvalidCollectionOwnership, message, std::move(v_labels));
				}

				void forgetOtherOrders (const Identity list, Path &path) {
						std::erase_if(path.entries, [&] (const decltype(path.entries)::value_type &entry) {
								return entry.first != list && !distinctAllocations(entry.first, list, path);
						});
				}

				Handle removeOwned (Identity list, std::optional<std::uint64_t> index, Path &path) {
						forgetOtherOrders(list, path);
						const auto         it_order   = path.entries.find(list);
						Identity           id_removed = 0;
						std::set<Identity> s_remaining;
						if (it_order != path.entries.end() && index && *index < it_order->second.size()) {
								id_removed = it_order->second[*index];
								it_order->second.erase(it_order->second.begin() + *index);
								s_remaining.insert(it_order->second.begin(), it_order->second.end());
						}
						// A read through a dynamic index or a joined alias may name the released entry.
						for (std::map<Identity, ObjectFacts>::value_type &entry : path.objects) {
								std::optional<Ownership> &owner = entry.second.ownership;
								if (!owner || distinctAllocations(owner->list, list, path)) continue;
								if (id_removed && (distinctAllocations(entry.first, id_removed, path) || s_remaining.contains(entry.first))) continue;
								owner.reset();
						}
						if (!id_removed) path.entries.erase(list);
						return id_removed ? Handle{ .identity = id_removed, .presence = Presence::Present } : Handle{};
				}

				bool mayRunDestructor (const Analyzer &analyzer, const Symbol *allocation) {
						if (!allocation) return true;
						while (allocation && allocation != &objectRoot()) {
								for (const std::vector<Symbol> &group : allocation->members | std::views::values)
										if (std::ranges::any_of(group, [] (const Symbol &symbol) { return symbol.kind == SymbolKind::Destructor; })) return true;
								const ResultTypes &parents = analyzer.declarations.at(allocation).parents;
								const auto         it_base = std::ranges::find_if(parents, [] (const ResolvedType &parent) { return asClass(parent.declaration); });
								allocation                 = it_base == parents.end() ? nullptr : it_base->declaration;
						}
						return false;
				}
		}

		std::optional<std::uint64_t> LifetimeChecker::constantIndex (const Expression &index) const {
				const IntegerConstant *ic_value = std::get_if<IntegerConstant>(&bf_facts.expressions.at(&index).numericConstant);
				if (!ic_value || ic_value->negative || ic_value->magnitude.empty() || ic_value->magnitude.size() > 2) return {};
				std::uint64_t u64_index = ic_value->magnitude.front();
				if (ic_value->magnitude.size() == 2) u64_index |= static_cast<std::uint64_t>(ic_value->magnitude[1]) << 32;
				return u64_index;
		}

		void LifetimeChecker::appendOwned (Identity list, Handle item, const CallSite &call, Path &path) const {
				// The acquire intrinsic checks the argument at runtime when its liveness is unknown.
				bool b_runtime = false;
				access(item, path, call.suppliedArguments.front().getSpan(), false, b_runtime);
				if (item.identity) {
						const std::optional<Ownership> &owner = object(item.identity, path).ownership;
						if (owner) {
								if (b_emit) ownershipError("This object already belongs to an owning list", call, owner->acquiredAt);
								return;
						}
						for (Identity ancestor = list; ancestor;) {
								if (ancestor == item.identity) {
										const std::optional<Ownership> &parent = object(list, path).ownership;
										if (b_emit) ownershipError("This insertion would create an ownership cycle", call, parent ? parent->acquiredAt : nullptr);
										return;
								}
								const std::optional<Ownership> &parent = object(ancestor, path).ownership;
								ancestor                               = parent ? parent->list : 0;
						}
						path.objects[item.identity].ownership = Ownership{ .list = list, .acquiredAt = &call };
				}
				forgetOtherOrders(list, path);
				const auto it_order = path.entries.find(list);
				if (it_order == path.entries.end()) return;
				if (item.identity)
						it_order->second.push_back(item.identity);
				else
						path.entries.erase(it_order);
		}

		Handle LifetimeChecker::readOwned (Identity list, std::optional<std::uint64_t> index, const ResolvedType &type, Path &path) {
				const auto it_order = path.entries.find(list);
				if (it_order != path.entries.end()) {
						const std::vector<Identity> &order = it_order->second;
						if (order.empty() || (index && *index >= order.size())) return {};
						if (index) return { .identity = order[*index], .presence = Presence::Present };
				}
				const Handle h_read = fresh(type);
				if (h_read.identity) path.objects[h_read.identity].ownership = Ownership{ .list = list, .acquiredAt = nullptr };
				return h_read;
		}

		void LifetimeChecker::destroyOwned (Identity list, const Token &site, Path &path) const {
				if (!list || !olm_list.owner) return;
				std::map<Identity, std::vector<Identity>> m_children;
				for (const std::map<Identity, ObjectFacts>::value_type &entry : path.objects)
						if (entry.second.ownership) m_children[entry.second.ownership->list].push_back(entry.first);
				if (!m_children.contains(list)) return;
				std::vector<Identity> v_pending{ list };
				while (!v_pending.empty()) {
						const Identity id_nextChild = v_pending.back();
						v_pending.pop_back();
						const auto    it_children   = m_children.find(id_nextChild);
						const auto    it_order      = path.entries.find(id_nextChild);
						const Symbol *sym_allocated = object(id_nextChild, path).allocation;
						if (it_children == m_children.end() && it_order == path.entries.end() && sym_allocated != olm_list.owner) {
								if (mayRunDestructor(a_analyzer, sym_allocated)) break;
								continue;
						}
						// Cleanup detaches all direct children before the first user destructor can run.
						if (it_children != m_children.end()) {
								for (Identity const child : it_children->second) {
										ObjectFacts &of_child = path.objects[child];
										of_child.lifetime     = Lifetime::Dead;
										of_child.deletions.insert(&site);
								}
						}
						if (it_order == path.entries.end()) break;
						v_pending.insert(v_pending.end(), it_order->second.rbegin(), it_order->second.rend());
				}
		}

		Values LifetimeChecker::listCall (ListOperation operation, Identity list, Handle argument, const CallSite &call, const ExpressionInfo &info, Path &path) {
				switch (operation) {
						case ListOperation::Append:
								appendOwned(list, argument, call, path);
								break;
						case ListOperation::Get:
								return { readOwned(list, constantIndex(*call.suppliedArguments.front().expression), info.types.front(), path) };
						case ListOperation::Remove: {
								const Handle removed = removeOwned(list, constantIndex(*call.suppliedArguments.front().expression), path);
								if (removed.identity) return { removed };
								break;
						}
						case ListOperation::Clear:
								if (path.knownListSize(list) != 0) {
										destroyOwned(list, call.name, path);
										unknownEffect(path);
								}
								if (list) path.entries[list].clear();
								break;
						case ListOperation::Size:
						case ListOperation::Foreach:
								break;
				}
				return typedValues(info);
		}

		void LifetimeChecker::deleteObject (Handle handle, const ClassDeletionExpression &deletion, Path &path) const {
				if (!path.reachable || handle.presence == Presence::Absent) return;
				const ObjectFacts &facts = object(handle.identity, path);
				const bool         mayChangeOwnership =
				    olm_list.owner && (facts.allocation == olm_list.owner ? path.knownListSize(handle.identity) != 0 : mayRunDestructor(a_analyzer, facts.allocation));
				if (handle.identity && handle.presence == Presence::Present) {
						if (b_emit && facts.ownership) ownershipError("Only the owning list can delete this object", deletion, facts.ownership->acquiredAt);
						destroyOwned(handle.identity, deletion.keyword, path);
						ObjectFacts &deleted = path.objects[handle.identity];
						deleted.lifetime     = Lifetime::Dead;
						deleted.deletions.insert(&deletion.keyword);
				}
				unknownEffect(path, mayChangeOwnership);
				path.entries.erase(handle.identity);
		}

}
