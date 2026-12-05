// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <functional>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
		namespace {
				bool usesMethodTable (const ResolvedType &receiver, SymbolKind kind) {
						return (kind == SymbolKind::Method || kind == SymbolKind::StateMethodContract) &&
						       (asClass(receiver.declaration) || asInterface(receiver.declaration));
				}

				std::optional<MethodRef> overrideFor (const Symbol &declaration, const MethodRef &implementation) {
						if (implementation.symbol == &declaration) return std::nullopt;
						return implementation;
				}

				void appendDispatchMembers (const Analyzer &analyzer, const ResolvedType &receiver, std::string_view name, SymbolKind kind, MemberLookup lookup,
				                            std::vector<Candidate> &members) {
						const TypeDispatch &table = analyzer.dispatchFor(receiver);
						if (kind == SymbolKind::StateMethodContract) {
								for (const StateMethod &method : table.stateMethods) {
										if (method.contract.symbol->name.getNameKey() != name) continue;
										members.push_back({ .symbol    = method.contract.symbol,
										                    .arguments = analyzer.argumentsOf(method.contract.owner),
										                    .dispatch  = CallDispatch{ .kind = DispatchKind::State, .receiver = receiver, .contract = method.contract } });
								}
								return;
						}
						for (const MethodSlot &slot : table.methods) {
								if (slot.contract.symbol->name.getNameKey() != name) continue;
								const MethodRef &declaration = lookup == MemberLookup::Declaration && slot.implementation ? *slot.implementation : slot.contract;
								Candidate        candidate{ .symbol = declaration.symbol, .arguments = analyzer.argumentsOf(declaration.owner) };
								if (slot.implementation) candidate.overridingMethod = overrideFor(*declaration.symbol, *slot.implementation);
								if (slot.kind != DispatchKind::Direct) candidate.dispatch = CallDispatch{ .kind = slot.kind, .receiver = receiver, .contract = slot.contract };
								members.push_back(std::move(candidate));
						}
				}
		}

		std::vector<Candidate> Analyzer::members (const ResolvedType &type, std::string_view name, SymbolKind kind, MemberLookup lookup) const {
				std::vector<Candidate> v_members;
				if (!type.suffixes.empty()) {
						return v_members;
				}
				if (const Symbol *owner = primitiveOwner(type)) {
						const auto it = owner->members.find(name);
						if (it != owner->members.end())
								for (const Symbol &member : it->second)
										if (member.kind == kind) v_members.push_back({ .symbol = &member, .arguments = argumentsOf(type) });
						return v_members;
				}
				std::set<const Symbol *>                  s_path;
				std::function<void(const ResolvedType &)> visit = [&] (const ResolvedType &receiver) {
						if (receiver.parameter) {
								const ParameterContract pc_contract = parameterContract(*receiver.parameter);
								if (kind == SymbolKind::Constructor) {
										const auto guarantees = m_guarantees.find(pc_contract.parameter);
										if (guarantees != m_guarantees.end()) {
												for (const Symbol *sym : guarantees->second) {
														v_members.push_back({ .symbol = sym, .arguments = pc_contract.arguments });
												}
										}
										return;
								}
								const Symbol &owner = *m_genericOwners.at(pc_contract.parameter);
								if (!s_path.insert(&owner).second) {
										return;
								}
								for (const TypeParameterBound &bound : pc_contract.parameter->bounds) {
										if (const TypeReference *ref = std::get_if<TypeReference>(&bound.value)) {
												visit(substitute(this->type(*ref, owner), pc_contract.arguments));
										}
								}
								s_path.erase(&owner);
								return;
						}
						if (!receiver.declaration || !s_path.insert(receiver.declaration).second) {
								return;
						}
						if (usesMethodTable(receiver, kind)) {
								appendDispatchMembers(*this, receiver, name, kind, lookup, v_members);
								s_path.erase(receiver.declaration);
								return;
						}
						const Substitutions m_args = argumentsOf(receiver);
						const auto          it     = receiver.declaration->members.find(name);
						if (it != receiver.declaration->members.end()) {
								for (const Symbol &sym : it->second) {
										if (sym.kind == kind) {
												v_members.push_back({ .symbol = &sym, .arguments = m_args });
										}
								}
						}
						if (kind != SymbolKind::Constructor && kind != SymbolKind::Destructor) {
								for (const ResolvedType &parent : declarations.at(receiver.declaration).parents) {
										visit(substitute(parent, m_args));
								}
						}
						s_path.erase(receiver.declaration);
				};
				visit(type);
				if (v_members.size() < 2 || (!type.parameter && usesMethodTable(type, kind))) return v_members;
				if (kind == SymbolKind::Method) {
						std::stable_partition(v_members.begin(), v_members.end(),
						                      [&] (const Candidate &candidate) { return !asInterface(declarations.at(candidate.symbol).owner); });
				}
				// A diamond can reach one declaration twice. A derived override also occupies its parent's callable slot.
				std::vector<Candidate> unique;
				for (const Candidate &candidate : v_members) {
						const DeclarationInfo &current  = declarations.at(candidate.symbol);
						const auto             it_prior = std::ranges::find_if(unique, [&] (const Candidate &prior) {
                if (prior.symbol == candidate.symbol) {
                    return prior.arguments == candidate.arguments;
                }
                const DeclarationInfo &previous = declarations.at(prior.symbol);
                if (kind != SymbolKind::Method || previous.owner == current.owner || !previous.owner || !current.owner || !sameSignature(prior, candidate)) {
                    return false;
                }
                if (asClass(previous.owner) && asInterface(current.owner)) {
                    return true;
                }
                return accepts(substitute(ownerType(*current.owner), candidate.arguments), substitute(ownerType(*previous.owner), prior.arguments));
            });
						if (it_prior == unique.end()) {
								unique.push_back(candidate);
						}
				}
				return unique;
		}

		Candidate Analyzer::boundMethod (const ExpressionInfo &call, const ResolvedType &receiver, const Substitutions &arguments) const {
				// The template selects the overload. A concrete receiver can supply an implementation of the same method.
				Candidate c_contract{ .symbol = call.argumentContract };
				for (const Substitutions::value_type &entry : call.typeArguments) {
						c_contract.arguments.emplace(entry.first, substitute(entry.second, arguments));
				}
				if (call.dispatch) {
						c_contract.dispatch                 = *call.dispatch;
						c_contract.dispatch->receiver       = substitute(call.dispatch->receiver, arguments);
						c_contract.dispatch->contract.owner = substitute(call.dispatch->contract.owner, arguments);
						if (receiver.classReference()) {
								if (const MethodRef *implementation = dispatchFor(receiver).methodTarget(*c_contract.dispatch)) {
										c_contract.overridingMethod = overrideFor(*c_contract.symbol, *implementation);
										return c_contract;
								}
						}
				}
				for (const Candidate &c_target : members(receiver, call.argumentContract->name.getNameKey(), SymbolKind::Method, MemberLookup::CallContract)) {
						if (c_target.symbol == call.argumentContract) {
								c_contract.arguments.insert(c_target.arguments.begin(), c_target.arguments.end());
								c_contract.overridingMethod = c_target.overridingMethod;
								break;
						}
				}
				return c_contract;
		}
}
