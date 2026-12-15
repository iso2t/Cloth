// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Calls.rst

#include <algorithm>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/overload_resolution.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	std::vector<Candidate> BodyChecker::callCandidates (const CallExpression &node, const QualifiedScope *module) const {
		const auto functions = [&] (const Candidates &symbols) {
			std::vector<Candidate> group;
			for (const Symbol *symbol : symbols)
				if (symbol->kind == SymbolKind::Function) group.push_back(lexicalFunction(*symbol));
			if (group.empty() && !symbols.empty())
				fail(Code::NotCallable, node.name.getSpan(), "'" + node.name.getLexeme() + "' is not callable", &symbols.front()->name);
			return group;
		};
		if (module) return functions(module->members(node.name));
		checkDefaultName(node.name);
		if (const Binding *b_local = local(node.name.getNameKey()))
			fail(Code::NotCallable, node.name.getSpan(), "Local binding '" + node.name.getLexeme() + "' is not callable", b_local->name);
		std::vector<Candidate> group;
		if (owner && owner->kind == SymbolKind::State) {
			group = analyzer.members(analyzer.substitute(analyzer.ownerType(*owner), m_arguments), node.name.getNameKey(), SymbolKind::Method,
			                         MemberLookup::CallContract);
			for (Candidate &c_method : group) c_method.arguments.insert(m_arguments.begin(), m_arguments.end());
		}
		if (hasInstance() && group.empty()) {
			group = analyzer.members(selfType(), node.name.getNameKey(), SymbolKind::Method, MemberLookup::CallContract);
		}
		if (!group.empty()) checkValidatorReceiver(nullptr, node.getSpan());
		if (!group.empty() && rp_receiverPhase == ReceiverPhase::FieldInitializer) {
			fail(Code::PartialClassInstance, node.name.getSpan(), std::format("Methods on '{}' require a fully initialized instance", toString(KSelf)));
		}
		if (!group.empty() && pd_default) {
			fail(Code::InvalidParameterDefault, node.name.getSpan(), "A default cannot call a method on its receiver", &pd_default->name);
		}
		if (!group.empty()) return group;
		Candidates candidates;
		if (hasInstance())
			candidates = analyzer.lookup(context, node.name.getNameKey());
		else if (owner || di_signature.owner)
			candidates = analyzer.lookup(context, node.name.getNameKey(), SymbolKind::Function);
		if (candidates.empty()) candidates = analyzer.lookupFile(context, node.name.getNameKey());
		return functions(candidates);
	}

	ExpressionInfo BodyChecker::callLocal (const CallExpression &node, const Binding &binding) {
		checkDefaultName(node.name);
		const ExpressionInfo callee = name(node.name);
		if (callee.types.size() == 1 && callee.types.front().nullable() && callee.types.front().element().function())
			requirePresentOperand(callee.types.front(), node.name.getSpan());
		if (binding.deferred || callee.types.size() != 1 || !callee.types.front().function())
			fail(Code::NotCallable, node.name.getSpan(), "Local binding '" + node.name.getLexeme() + "' is not callable", binding.name);
		const ResolvedType &type       = callee.types.front();
		const auto          parameters = type.functionParameters();
		checkPositionalArguments(node, node.typeArguments ? &*node.typeArguments : nullptr, parameters.size(), parameters.size());
		bool                       continues = true;
		std::optional<BodyChecker> unreachable;
		for (std::size_t i = 0; i < parameters.size(); ++i)
			continues &= onPath(continues, unreachable).checkArgument(*node.suppliedArguments[i].expression, parameters[i], true).fallsThrough;
		if (continues) invalidateShared();
		const auto results = type.functionResults();
		return { .types = ResultTypes(results.begin(), results.end()), .callsLocal = true, .fallsThrough = continues };
	}

	ExpressionInfo BodyChecker::call (const CallExpression &node, const ResultTypes *expected) {
		if (const Binding *binding = local(node.name.getNameKey())) return callLocal(node, *binding);
		const std::vector<Candidate> group = callCandidates(node);
		if (group.empty() && node.typeArguments) checkTypeArguments(*node.typeArguments);
		return callOverloads(node, group, expected);
	}

	ExpressionInfo BodyChecker::callOverloads (const CallExpression &node, const std::vector<Candidate> &group, const ResultTypes *expected) {
		const auto *typeArguments = node.typeArguments ? &*node.typeArguments : nullptr;
		if (node.name.getNameKey() == "format") {
			for (const auto &candidate : group) {
				const auto *renderer = analyzer.formatRenderer(*candidate.symbol);
				if (!renderer) continue;
				if (group.size() > 1) {
					// Prefer any ordinary overload selected for the written arguments.
					try {
						const auto choice = selectCall(node.name, node.getSpan(), node.suppliedArguments, group, typeArguments, nullptr, expected);
						if (choice.match.candidate->symbol != candidate.symbol) break;
					} catch (const cde::ClothDiagnostic &error) {
						if (error.getCode() != Code::NoMatchingCall && error.getCode() != Code::GenericInferenceFailed) throw;
					}
				}
				if (auto packed = checkFormatCall(node, candidate, *renderer)) {
					remember(node.name, candidate.symbol->name);
					return std::move(*packed);
				}
				break;
			}
		}
		const auto  console       = [&] (const Candidate &candidate) { return analyzer.consoleOverload(*candidate.symbol); };
		const bool  consoleOnly   = !group.empty() && std::ranges::all_of(group, console);
		const auto  checkConsole  = [&] {
			const auto arity              = [&] (const Candidate &candidate) { return analyzer.declarations.at(candidate.symbol).parameters.size(); };
			const auto [minimum, maximum] = std::ranges::minmax(group | std::views::transform(arity));
			const bool variadic           = std::ranges::any_of(group, [&] (const Candidate &candidate) {
				const auto &parameters = callable(*candidate.symbol)->parameters;
				return !parameters.empty() && parameters.front().type.ellipsis() && console(candidate);
			});
			checkPositionalArguments(node, nullptr, minimum, variadic ? std::numeric_limits<std::size_t>::max() : maximum);
		};
		if (consoleOnly) checkConsole();
		ExpressionInfo ei_call = invoke(node.name, node.getSpan(), node.suppliedArguments, group, typeArguments, nullptr, nullptr, expected);
		if (ei_call.consumedOwner && !ei_call.types.empty() && heapDestination != &node)
			fail(Code::InvalidHeapOwnership, node.getSpan(),
			     std::format("Initialize a receiving local, return {}(owner), or pass it directly to a value parameter", node.name.getLexeme()),
			     ei_call.consumedOwner);
		const auto &signature = analyzer.declarations.at(ei_call.symbol);
		if (heapDestination == &node && signature.acceptsHeapArguments && signature.returns.size() == 1 && !signature.returns.front().borrowDepth() &&
		    (!expected || *expected == ei_call.types))
			ei_call.heapResult = ei_call.instance ? &ei_call.instance->signature : &signature;
		if (!consoleOnly && analyzer.consoleOverload(*ei_call.symbol)) checkConsole();
		if (ei_call.fallsThrough && ei_call.symbol->kind == SymbolKind::Method && asStruct(owner)) invalidateReceiver({ .place = { .root = &context.name } });
		return ei_call;
	}

	std::vector<Candidate> BodyChecker::methodCandidates (const MemberCallExpression &site, const ResolvedType &receiver) const {
		receiverClassBound(*site.receiver, receiver);
		if (!m_arguments.empty()) {
			const ExpressionFacts &m_open  = openFacts().expressions;
			const auto             it_call = m_open.find(&site);
			if (const auto it_receiver = m_open.find(site.receiver.get()); it_receiver != m_open.end() && it_call != m_open.end() &&
			                                                               it_call->second.argumentContract && it_receiver->second.types.size() == 1 &&
			                                                               it_receiver->second.types.front().parameter) {
				return { analyzer.boundMethod(it_call->second, receiver, m_arguments) };
			}
		}
		return analyzer.members(receiver, site.name.getNameKey(), SymbolKind::Method, MemberLookup::CallContract);
	}

	void BodyChecker::unknownMember (const MemberCallExpression &call, std::string_view receiver) const {
		if (call.typeArguments) checkTypeArguments(*call.typeArguments);
		checkArgumentNames(call, 0);
		fail(Code::UnknownMember, call.name.getSpan(), std::format("Unknown method '{}' on {}", call.name.getLexeme(), receiver));
	}

	ExpressionInfo BodyChecker::memberCall (const MemberCallExpression &node, const ResultTypes *expected) {
		if (record || ef_probeConstants || !checksNumericMethod(node.name.getNameKey())) return resolveMemberCall(node, expected);

		// A numeric method can reject its own constant operands before an enclosing overload is selected.
		ExpressionFacts constants;
		BodyChecker     probe   = *this;
		probe.ef_probeConstants = &constants;
		ExpressionInfo result   = probe.resolveMemberCall(node, expected);
		fs_flow                 = std::move(probe.fs_flow);
		return result;
	}

	ExpressionInfo BodyChecker::resolveMemberCall (const MemberCallExpression &node, const ResultTypes *expected) {
		if (const auto type = receiverType(*node.receiver)) {
			const auto functions = analyzer.members(*type, node.name.getNameKey(), SymbolKind::Function);
			if (functions.empty()) {
				if (!analyzer.members(*type, node.name.getNameKey(), SymbolKind::Method).empty())
					fail(Code::UnknownMember, node.name.getSpan(),
					     std::format("Call method '{}' on an instance of {}", node.name.getLexeme(), type->spelling()));
				fail(Code::UnknownMember, node.name.getSpan(), std::format("Unknown function '{}' on type {}", node.name.getLexeme(), type->spelling()));
			}
			return callOverloads(node, functions, expected);
		}
		const ExpressionInfo    ei_receiver = scalarInfo(*node.receiver);
		const TypeArgumentList *tal_types   = node.typeArguments ? &*node.typeArguments : nullptr;
		if (auto numeric = numericMethodCall(node, ei_receiver, expected)) return std::move(*numeric);
		if (auto text = textMethodCall(node, ei_receiver, expected)) return std::move(*text);
		const std::optional<ArrayMutation> opt_mutation = arrayMutationNamed(node.name.getNameKey());
		if (!ei_receiver.fallsThrough) {
			if (!opt_mutation) unknownMember(node, "a non-returning receiver");
			ResolvedType rt_array(KInteger);
			rt_array.suffixes.emplace_back(ArraySuffix{});
			return mutateArray(node, { .types = { rt_array }, .fallsThrough = false }, *opt_mutation);
		}
		const ResolvedType &rt_receiver = ei_receiver.types.front();
		if (rt_receiver.nullable()) {
			const ResolvedType rt_payload = rt_receiver.element();
			if (!rt_payload.declaration && !rt_payload.parameter && !rt_payload.array() &&
			    (textMethodNamed(node.name.getNameKey(), rt_payload) || analyzer.members(rt_payload, node.name.getNameKey(), SymbolKind::Method).empty()))
				unknownMember(node, rt_receiver.spelling());
			fail(Code::NullablePayloadAccess, node.getSpan(), std::format("Use {} to call a member of a nullable receiver", toString(OSafeDot)));
		}
		checkValidatorReceiver(node.receiver.get(), node.getSpan());
		if (rt_receiver.array() && opt_mutation) {
			if (readOnlyDefaultRoot(*node.receiver))
				fail(Code::InvalidParameterDefault, node.name.getSpan(), "A default cannot mutate a read-only receiver", &pd_default->name);
			return mutateArray(node, ei_receiver, *opt_mutation);
		}
		const std::vector<Candidate> v_methods = methodCandidates(node, rt_receiver);
		if (v_methods.empty()) {
			const auto functions = analyzer.members(rt_receiver, node.name.getNameKey(), SymbolKind::Function);
			if (std::ranges::any_of(functions, [&] (const Candidate &function) { return analyzer.accessible(function, context); }))
				fail(Code::UnknownMember, node.name.getSpan(),
				     std::format("Call the type function as {}.{}(...)", rt_receiver.spelling(), node.name.getLexeme()));
			unknownMember(node, rt_receiver.spelling());
		}
		if (!rt_receiver.primitiveFamily() && readOnlyDefaultRoot(*node.receiver))
			fail(Code::InvalidParameterDefault, node.name.getSpan(), "A default cannot call a method on a read-only receiver", &pd_default->name);
		if (rp_receiverPhase == ReceiverPhase::FieldInitializer && ei_receiver.receiverFieldPath == ReceiverFieldPath::Stored &&
		    asStruct(rt_receiver.declaration))
			fail(Code::PartialClassInstance, node.receiver->getSpan(), "A method on a stored field requires a fully initialized instance");
		ExpressionInfo ei_call = invoke(node.name, node.getSpan(), node.suppliedArguments, v_methods, tal_types, nullptr,
		                                rt_receiver.declaration && !analyzer.referenceType(rt_receiver) ? node.receiver.get() : nullptr, expected);
		if (ei_call.fallsThrough) mutatingReceiver(*node.receiver, rt_receiver);
		return ei_call;
	}

	ExpressionInfo BodyChecker::create (const ClassCreationExpression &node) {
		std::optional<ResolvedType> opt_receiver = receiverType(*node.receiver, true);
		if (!opt_receiver || (!asClass(opt_receiver->declaration) && !opt_receiver->parameter) || !opt_receiver->suffixes.empty()) {
			fail(Code::InvalidClassLifecycle, node.receiver->getSpan(), std::format("{} requires a class type or a constructor bound", toString(KNew)));
		}
		ResolvedType &rt = *opt_receiver;
		// The guarantee owns its call syntax, even if the concrete constructor uses different labels or defaults.
		const Symbol *sym_guarantee = nullptr;
		Substitutions m_guaranteeArguments;
		if (!m_arguments.empty()) {
			const BodyFacts &bf_open = openFacts();
			if (const auto it_open = bf_open.expressions.find(&node);
			    it_open != bf_open.expressions.end() && it_open->second.argumentContract &&
			    dynamic_cast<const ConstructorGuaranteeDeclaration *>(callable(*it_open->second.argumentContract))) {
				sym_guarantee        = it_open->second.argumentContract;
				m_guaranteeArguments = m_arguments;
				for (const Substitutions::value_type &entry : it_open->second.typeArguments)
					m_guaranteeArguments.insert_or_assign(entry.first, analyzer.substitute(entry.second, m_arguments));
			}
		}
		std::vector<Candidate> constructors;
		if (sym_guarantee) {
			constructors.push_back({ .symbol = sym_guarantee, .arguments = m_guaranteeArguments });
		} else {
			constructors = analyzer.members(rt, rt.name, SymbolKind::Constructor);
		}
		if (constructors.empty()) {
			fail(Code::InvalidClassLifecycle, node.getSpan(), "No constructor declared for " + rt.spelling());
		}
		const TypeParameterList *params     = rt.declaration ? typeParameters(*rt.declaration) : nullptr;
		const auto              *annotation = dynamic_cast<const TypeReceiverExpression *>(node.receiver.get());
		const TypeArgumentList  *written    = annotation && annotation->annotation.getApplication() ? &*annotation->annotation.getApplication() : nullptr;
		if (params && !sym_guarantee) {
			for (Candidate &candidate : constructors) {
				candidate.inferOwner = params;
				for (const TypeParameterDeclaration &tp_parameter : params->parameters) candidate.arguments.erase(&tp_parameter);
			}
		}
		ExpressionInfo result = invoke(node.name, node.getSpan(), node.suppliedArguments, constructors, params && !sym_guarantee ? written : nullptr);
		if (params && !sym_guarantee) rt = analyzer.substitute(analyzer.ownerType(*rt.declaration), result.typeArguments);
		analyzer.checkBounds(rt, node.getSpan(), context);
		if (sym_guarantee) {
			ResultTypes v_parameters;
			for (const ResolvedType &rt_parameter : analyzer.declarations.at(sym_guarantee).parameters) {
				v_parameters.push_back(analyzer.substitute(rt_parameter, m_guaranteeArguments));
			}
			result.symbol = analyzer.constructorFor(rt, v_parameters, nullptr);
			if (!result.symbol) fail(Code::UnsatisfiedGenericBound, node.getSpan(), "Missing guaranteed constructor", &sym_guarantee->name);
			remember(node.name, result.symbol->name);
			if (record) {
				result.instance         = analyzer.useCallable(*result.symbol, analyzer.argumentsOf(rt), context, node.getSpan());
				result.contractInstance = analyzer.guaranteeOwner(*sym_guarantee, m_guaranteeArguments, context, node.getSpan());
			}
		}
		if (record) {
			TokenSpan ts_use = node.getSpan();
			if (written) ts_use = written->hasPlaceholders() ? written->getSpan() : node.receiver->getSpan();
			analyzer.useType(rt, context, ts_use);
			bf_facts.expressions.at(node.receiver.get()).representedType = rt;
		}
		result.types = { rt };
		return result;
	}
}
