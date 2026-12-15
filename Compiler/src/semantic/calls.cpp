// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Calls.rst

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statements.hpp>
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
	ExpressionInfo BodyChecker::checkArgument (const Expression &argument, const ResolvedType &parameter, bool contextual, bool writable) {
		if (parameter.reference()) {
			const ResolvedType target = parameter.element();
			ExpressionInfo     actual = scalarInfo(argument, nullptr, {}, target.pointerDepth());
			if (actual.fallsThrough) requireReference(actual, target, writable, argument.getSpan());
			return actual;
		}
		ExpressionInfo actual = scalarInfo(argument, contextual ? &parameter : nullptr, FloatContext{ .contextual = contextual }, parameter.pointerDepth());
		if (!actual.fallsThrough) return actual;
		const TokenSpan span = argument.getSpan();
		require(actual.types, { parameter }, span);
		if (record && hasArrayShape(parameter)) refineShape(parameter, shapeOf(argument, actual.types.front()), &span);
		return actual;
	}

	static PointerBorrow argumentBorrow (const ExpressionInfo &argument, const ResolvedType &parameter) {
		return parameter.reference() && argument.storage ? argument.storage->addressBorrow(argument.slotRegions()) : argument.borrow;
	}

	bool BodyChecker::checkArguments (const std::vector<CallArgument> &arguments, const CallMatch &match, const std::vector<ArgumentProbe> &probes,
	                                  const bool contextual, std::vector<PointerBorrow> *borrows) {
		bool                       b_continues = true;
		std::optional<BodyChecker> opt_unreachable;
		for (std::size_t st_source = 0; st_source < arguments.size(); ++st_source) {
			const ResolvedType &rt_parameter    = match.parameters[st_source];
			const Expression   &e_argument      = *arguments[st_source].expression;
			BodyChecker        &bc_operand      = onPath(b_continues, opt_unreachable);
			const auto &[result, before, after] = probes[st_source];
			// Only value parameters can reuse a probe by its value type. Replay references against the argument's storage and write access.
			const bool reusableValue = !rt_parameter.reference() && result && before == bc_operand.fs_flow;
			const bool b_fits        = reusableValue && (!result->fallsThrough || analyzer.accepts(rt_parameter, result->types.front()));
			const bool refineDefault = result && result->resultUsesTypeDefault && result->fallsThrough && result->types.front() != rt_parameter;
			// Written arguments determine a nested call's result unless inference fell back to a type default.
			if (reusableValue && !b_fits && !refineDefault && dynamic_cast<const CallSite *>(&e_argument)) {
				require(result->types, { rt_parameter }, e_argument.getSpan());
			}
			if (b_fits && !refineDefault && !record && !we_capture && (!contextual || dynamic_cast<const CallSite *>(&e_argument))) {
				// Reuse an already typed operand only with the same incoming facts, then carry its effects to the next written argument.
				bc_operand.fs_flow = after;
				b_continues &= result->fallsThrough;
				continue;
			}
			const bool           acceptsCell = analyzer.declarations.at(match.candidate->symbol).acceptsHeapArguments && !rt_parameter.borrowDepth();
			const auto          *outer       = std::exchange(bc_operand.heapDestination, acceptsCell ? &e_argument : nullptr);
			const ExpressionInfo actual = bc_operand.checkArgument(e_argument, rt_parameter, contextual, match.parameterForArgument(st_source).isMutable());
			bc_operand.heapDestination  = outer;
			// A conversion reads the returned payload. Only an exact parameter can take over its storage.
			if (record && actual.heapResult && actual.fallsThrough && actual.types.front() != rt_parameter)
				bf_facts.expressions.at(&e_argument).heapResult = nullptr;
			if (actual.consumedOwner && actual.fallsThrough) {
				if (actual.types.front() != rt_parameter)
					fail(Code::InvalidHeapOwnership, e_argument.getSpan(), "Moving storage requires the same source and destination type",
					     actual.consumedOwner);
				if (record && bc_operand.storageBinding(actual.consumedOwner)->constrained) analyzer.program.borrowsConstrainedLocals = true;
			}
			if (borrows) (*borrows)[st_source] = argumentBorrow(actual, rt_parameter);
			b_continues &= actual.fallsThrough;
		}
		return b_continues;
	}

	ExpressionInfo BodyChecker::invoke (const Token &name, const TokenSpan &span, const std::vector<CallArgument> &arguments,
	                                    const std::vector<Candidate> &group, const TypeArgumentList *typeArguments, const ResultTypes *knownArguments,
	                                    const Expression *storedReceiver, const ResultTypes *expected) {
		const ReceiverProofs v_proofs = receiverProofs(arguments.empty() ? nullptr : storedReceiver);
		ExpressionInfo       ei_call  = bindCall(name, span, arguments, group, typeArguments, knownArguments, v_proofs, expected);
		if (ei_call.fallsThrough && !ei_call.consumedOwner) {
			const auto &parameters = analyzer.declarations.at(ei_call.argumentContract).parameters;
			const bool  mayReachObjects =
			    ei_call.argumentContract->kind != SymbolKind::Function ||
			    std::ranges::any_of(parameters, [] (const ResolvedType &type) { return type.declaration || type.parameter || type.function(); });
			// With only primitive values and explicit borrows, bindCall has already invalidated every slot the callee can write.
			if (mayReachObjects || std::ranges::none_of(parameters, [] (const ResolvedType &type) { return type.reference() || type.pointerDepth(); }))
				invalidateShared(mayReachObjects);
		}
		return ei_call;
	}

	static PointerBorrow returnedBorrow (const DeclarationInfo &signature, const ArgumentPlacement &placement, const std::vector<PointerBorrow> &borrows) {
		PointerBorrow result;
		if (const auto source = signature.borrowResultArgument(placement.destinations)) result = borrows[*source];
		const std::size_t depth = signature.returns.front().borrowDepth();
		// Following an intermediate slot preserves its lifetime contract, but the callee may have redirected it.
		if (result.regions.size() != depth) result.target = {};
		result.regions.resize(depth);
		return result;
	}

	ExpressionInfo BodyChecker::bindCall (const Token &name, const TokenSpan &span, const std::vector<CallArgument> &written,
	                                      const std::vector<Candidate> &group, const TypeArgumentList *typeArguments, const ResultTypes *knownArguments,
	                                      const ReceiverProofs &proofs, const ResultTypes *expected) {
		CallSelection    selection = selectCall(name, span, written, group, typeArguments, knownArguments, expected);
		CallMatch       &best      = selection.match;
		const auto      &arguments = best.groupedArguments ? *best.groupedArguments : written;
		const Candidate &candidate = *best.candidate;
		const Symbol    &contract  = *candidate.symbol;
		const Symbol    &target    = best.target();
		if (best.consumedOwner && best.parameters.front() != *storageBinding(best.consumedOwner)->type)
			fail(Code::InvalidHeapOwnership, span, std::format("{} requires the declared payload type of its owner", name.getLexeme()), best.consumedOwner);
		if (best.consumedOwner && di_signature.acceptsHeapArguments) {
			const auto &parameters = callable(context)->parameters;
			const auto  parameter  = std::ranges::find_if(parameters, [&] (const ParameterDeclaration &p) { return &p.name == best.consumedOwner; });
			if (parameter != parameters.end()) {
				if (pd_default) fail(Code::InvalidParameterDefault, span, "A default can only read an earlier parameter", &parameter->name);
				if (record) {
					di_signature.requiredHeapParameters.try_emplace(parameter - parameters.begin(), &name);
					bf_facts.heapOwners.emplace(&parameter->name, &parameter->name);
					if (bf_facts.referencedLocals.contains(&parameter->name)) analyzer.program.borrowsObjectFields = true;
				}
			}
		}
		if (contract.visibility == Visibility::Private && asInterface(analyzer.declarations.at(&contract).owner) && !callable(contract)->executableBody()) {
			fail(Code::MissingInterfaceImplementation, span, "Private interface method '" + name.getLexeme() + "' has no body", &contract.name);
		}
		bool                       b_continues = true;
		std::vector<PointerBorrow> borrows;
		if (std::ranges::any_of(best.parameters, [] (const ResolvedType &type) { return type.reference() || type.pointerDepth(); })) {
			for (std::size_t i = 0; i < selection.probes.size(); ++i) {
				const std::optional<ExpressionInfo> &result = selection.probes[i].result;
				borrows.push_back(result ? argumentBorrow(*result, best.parameters[i]) : PointerBorrow{});
			}
		}
		if (!knownArguments || best.rank == CallRank::Contextual) {
			// Repeating each successful trial in a probe doubles the work at every nested call.
			// Recording the selected contract and collecting borrows still require argument replay.
			if (best.trial && borrows.empty()) {
				fs_flow     = std::move(best.trial->after);
				b_continues = best.trial->continues;
			} else if (!record && !we_capture && best.rank != CallRank::Contextual && !best.groupedArguments) {
				fs_flow     = std::move(selection.naturalFlow);
				b_continues = selection.naturalContinues;
			} else {
				b_continues = checkArguments(arguments, best, selection.probes, best.rank == CallRank::Contextual || best.groupedArguments,
				                             borrows.empty() ? nullptr : &borrows);
			}
		}
		if (b_continues) requireReceiverProofs(proofs);
		if (b_continues && !borrows.empty()) {
			WriteEffects writes;
			for (std::size_t i = 0; i < arguments.size(); ++i) {
				if (dynamic_cast<const NullLiteral *>(arguments[i].expression.get())) continue;
				const bool mayWrite = collectArgumentWrites(writes, best.parameters[i], best.parameterForArgument(i).isMutable(), borrows[i].target);
				if (pd_default && mayWrite)
					fail(Code::InvalidParameterDefault, arguments[i].getSpan(), "A default cannot pass a writable borrow to another function",
					     &pd_default->name);
			}
			invalidateBorrows(writes);
		}
		if (b_continues && !arguments.empty() && analyzer.consoleOverload(target) && typeParameters(target)) {
			const auto &actual = selection.probes.front().result;
			checkConsoleText(name, *arguments.front().expression, actual ? actual->types.front() : best.parameters.front());
		}
		ResultTypes             results = analyzer.callResults(contract, best.substitutions, candidate.operatorWidth);
		std::set<const Token *> heapSources;
		if (b_continues && analyzer.declarations.at(&contract).acceptsHeapArguments && !knownArguments) {
			for (std::size_t i = 0; i < arguments.size(); ++i) {
				const auto *actual = record                     ? &bf_facts.expressions.at(arguments[i].expression.get()) :
				                     selection.probes[i].result ? &*selection.probes[i].result :
				                                                  nullptr;
				if (!actual || (!actual->consumedOwner && !actual->heapResult) || actual->heapSources.empty() || actual->types.size() != 1 ||
				    actual->types.front() != best.parameters[i])
					continue;
				// Ownership enters the callee after evaluation of all arguments, including later reads through a borrow.
				for (const auto *source : actual->heapSources) invalidate({ .root = source });
				if (results == actual->types) heapSources.insert(actual->heapSources.begin(), actual->heapSources.end());
			}
		}
		if (best.consumedOwner && !results.empty()) {
			const auto &source = *storageBinding(best.consumedOwner);
			heapSources        = source.heapSources;
			heapSources.insert(source.valueRoot());
		}
		PointerBorrow                     resultBorrow;
		std::optional<AddressableStorage> storage;
		if (std::ranges::any_of(results, &ResolvedType::borrowDepth)) {
			resultBorrow = returnedBorrow(analyzer.borrowResultContract(contract, span), best.placement, borrows);
			// A returned reference argument can expose a named slot even when its caller never wrote an explicit address-of.
			if (resultBorrow.target.slot) analyzer.borrowedLocals.insert(resultBorrow.target.slot);
			if (resultBorrow.target.aggregateRoot) analyzer.borrowedLocals.insert(resultBorrow.target.aggregateRoot);
			if (results.front().reference()) {
				results.front() = results.front().element();
				storage = AddressableStorage{ .type = results.front(), .region = resultBorrow.regions.back(), .writable = true, .target = resultBorrow.target };
				resultBorrow = {};
			}
		}
		remember(name, target.name);
		const GenericInstance *gi_contract = nullptr, *gi_target = nullptr;
		if (record && !best.consumedOwner) {
			const ResolvedType *rt_host = candidate.dispatch && candidate.dispatch->kind == DispatchKind::State ? &candidate.dispatch->contract.owner : nullptr;
			const TokenSpan     ts_use  = typeArguments ? typeArguments->getSpan() : span;
			gi_target = gi_contract = analyzer.useCallable(contract, best.substitutions, context, ts_use, rt_host, candidate.operatorWidth);
			if (candidate.dispatch) analyzer.useDispatch(*candidate.dispatch, best.substitutions, context, span);
			if (candidate.overridingMethod) {
				Substitutions m_target = analyzer.argumentsOf(candidate.overridingMethod->owner);
				if (const TypeParameterList *tpl_method = typeParameters(target)) {
					const TypeParameterList &tpl_contract = *typeParameters(contract);
					for (std::size_t st_index = 0; st_index < tpl_method->parameters.size(); ++st_index) {
						m_target.emplace(&tpl_method->parameters[st_index], best.substitutions.at(&tpl_contract.parameters[st_index]));
					}
				}
				gi_target = analyzer.useCallable(target, m_target, context, span);
			}
		}
		return { .types                 = std::move(results),
		         .symbol                = &target,
		         .binding               = nullptr,
		         .consumedOwner         = best.consumedOwner,
		         .heapSources           = std::move(heapSources),
		         .argumentContract      = &contract,
		         .resultUsesTypeDefault = best.resultInference == ResultInference::Defaulted,
		         .parameterForArgument  = std::move(best.placement.destinations),
		         .omittedParameters     = std::move(best.placement.omitted),
		         .groupedArguments      = std::move(best.groupedArguments),
		         .fallsThrough          = b_continues && !exitsProcess(analyzer.declarations.at(&target).intrinsic),
		         .typeArguments         = std::move(best.substitutions),
		         .instance              = gi_target,
		         .contractInstance      = gi_contract,
		         .dispatch              = candidate.dispatch,
		         .borrow                = std::move(resultBorrow),
		         .storage               = std::move(storage) };
	}

	void Analyzer::recordHeapReturn (DeclarationInfo &signature, const Expression &site, const ExpressionInfo &value) {
		v_heapReturns.push_back({ &signature, &site, value.heapResult, value.suppliesHeapCell(site) });
	}

	void Analyzer::recordHeapBinding (BodyFacts &facts, const BindingDeclaration &binding, const DeclarationInfo &producer) {
		v_heapBindings.push_back({ &facts, &binding, &producer });
	}

	void Analyzer::resolveHeapReturns () {
		// Propagate from actual allocations and moves through resolved calls, including recursive forwarding cycles.
		std::unordered_map<const DeclarationInfo *, std::vector<const HeapReturn *>> callers;
		std::vector<DeclarationInfo *>                                               pending;
		const auto                                                                   mark = [&] (const HeapReturn &site) {
			if (site.signature->heapReturn) return;
			site.signature->heapReturn = site.site;
			pending.push_back(site.signature);
		};
		for (const auto &site : v_heapReturns) {
			if (site.explicitCell) mark(site);
			if (site.producer) callers[site.producer].push_back(&site);
		}
		while (!pending.empty()) {
			const auto *producer = pending.back();
			pending.pop_back();
			if (const auto found = callers.find(producer); found != callers.end())
				for (const auto *site : found->second) mark(*site);
		}
		for (const auto &site : v_heapReturns) {
			if (site.signature->heapReturn && !site.explicitCell && !(site.producer && site.producer->heapReturn))
				throw cde::ClothDiagnostic(Code::InvalidHeapOwnership, "Every returning path must agree on heap ownership",
				                           { { .span = site.site->getSpan(), .text = "this return copies a value" },
				                             { .span = site.signature->heapReturn->getSpan(), .text = "this return transfers a heap cell" } });
		}
		for (const auto &[facts, binding, producer] : v_heapBindings) {
			if (!producer->heapReturn) continue;
			if (!binding->options.empty())
				fail(Code::InvalidHeapOwnership, binding->options.front().span, "Declare the constraint when allocating the heap cell", &binding->name);
			facts->heapOwners.emplace(&binding->name, &binding->name);
			program.borrowsObjectFields |= facts->referencedLocals.contains(&binding->name);
			const auto &type = facts->localTypes.at(&binding->name);
			// A later move or borrow can expose bounds declared in the producer.
			program.borrowsConstrainedLocals |= type.integer() || type.floating();
		}
	}

	// Bodies and generic instances can be checked after their callers. Validate the resolved calls once their contracts are complete.
	void Analyzer::checkHeapCalls (const BodyFacts &facts) const {
		for (const auto &[node, info] : facts.expressions) {
			if (!info.symbol || info.symbol->kind != SymbolKind::Function) continue;
			const auto &signature = info.instance ? info.instance->signature : declarations.at(info.symbol);
			if (info.consumedOwner && !facts.heapOwners.contains(info.consumedOwner))
				fail(Code::InvalidHeapOwnership, node->getSpan(), info.symbol->name.getLexeme() + " requires a local that owns a heap allocation",
				     info.consumedOwner);
			const auto *call = dynamic_cast<const CallExpression *>(node);
			if (!call) {
				if (!isDeclarationName(*node)) continue;
				if (signature.heapReturn)
					fail(Code::InvalidHeapOwnership, node->getSpan(), "Call a function that returns a heap owner directly", &info.symbol->name);
				if (!signature.requiredHeapParameters.empty())
					fail(Code::InvalidHeapOwnership, node->getSpan(), "Call a function that consumes a heap parameter directly",
					     signature.requiredHeapParameters.begin()->second);
				continue;
			}
			for (const auto &[index, use] : signature.requiredHeapParameters) {
				const auto        source   = std::ranges::find(info.parameterForArgument, index);
				const Expression *argument = source == info.parameterForArgument.end() ?
				                                 nullptr :
				                                 info.boundArguments(call->suppliedArguments).at(source - info.parameterForArgument.begin()).expression.get();
				if (argument) {
					const auto &actual = facts.expressions.at(argument);
					if (!actual.fallsThrough || actual.suppliesHeapCell(*argument)) continue;
				}
				const Token &parameter = callable(*info.symbol)->parameters[index].name;
				throw cde::ClothDiagnostic(
				    Code::InvalidHeapOwnership, std::format("Parameter '{}' of '{}' requires a heap owner", parameter.getLexeme(), call->name.getLexeme()),
				    { { .span = argument ? argument->getSpan() : call->getSpan(), .text = "supply new(value), move(owner), or an owning call result here" },
					  { .span = use->getSpan(), .text = "parameter consumed here" } });
			}
		}
	}
}
