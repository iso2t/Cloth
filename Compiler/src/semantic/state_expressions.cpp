// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/objects/States.rst

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	const Symbol *BodyChecker::qualifiedTestState (const TypeCheckExpression &test) const {
		const auto *access = dynamic_cast<const ProviderAccessExpression *>(test.valueCandidate.get());
		if (!access) return nullptr;
		const auto scope = scopeReceiver(*access->receiver);
		if (!scope) return nullptr;
		const Candidates symbols = scope->members(access->name);
		if (std::ranges::any_of(symbols, [] (const Symbol *s) { return s->kind == SymbolKind::Type; })) return nullptr;
		for (const Symbol *symbol : symbols)
			if (symbol->kind == SymbolKind::State) return symbol;
		return nullptr;
	}

	std::optional<Candidate> BodyChecker::stateTarget (const ResolvedType &receiver, const Token &name, const Expression &operand, bool allowType,
	                                                   const Symbol *definition) const {
		const auto selection = findStateTarget(receiver, name, operand, definition);
		if (selection) return selection;
		const bool attachedSelf = rt_attachment && isSelfReference(operand);
		if (definition || ((!allowType || !analyzer.hasTypeName(context, name)) && (attachedSelf || analyzer.hasStateName(context, name.getNameKey())))) {
			const auto &host = attachedSelf ? *rt_attachment : receiver;
			fail(Code::InvalidStateTarget, name.getSpan(), host.spelling() + " does not support state '" + name.getLexeme() + "'");
		}
		return {};
	}

	std::optional<Candidate> BodyChecker::findStateTarget (const ResolvedType &receiver, const Token &name, const Expression &operand,
	                                                       const Symbol *definition) const {
		const bool               b_attachedSelf = rt_attachment && isSelfReference(operand);
		const ResolvedType       host           = b_attachedSelf ? *rt_attachment : receiver.nullable() ? receiver.element() : receiver;
		std::optional<Candidate> opt_state;
		if (analyzer.program.numberConstraintState && (analyzer.numeric(host) || analyzer.program.isNumber(host)) &&
		    (definition ? definition : analyzer.lookupFileState(context, name.getNameKey())) == analyzer.program.numberConstraintState) {
			opt_state = Candidate{ .symbol = analyzer.program.numberConstraintState };
		} else if (host.suffixes.empty() && asClass(host.declaration)) {
			const TypeDispatch &td_table = analyzer.dispatchFor(host);
			const auto          it_state = td_table.states.find(name.getNameKey());
			if (it_state != td_table.states.end())
				opt_state = Candidate{ .symbol = it_state->second.selection, .arguments = analyzer.argumentsOf(it_state->second.owner) };
		} else if (host.parameter) {
			for (SymbolKind const kind : { SymbolKind::State, SymbolKind::StateAttachment }) {
				const std::vector<Candidate> v_states = analyzer.members(host, name.getNameKey(), kind);
				if (!v_states.empty()) {
					opt_state = v_states.front();
					break;
				}
			}
		}
		if (opt_state) {
			if (definition && opt_state->symbol != definition && analyzer.declarations.at(opt_state->symbol).attachedState != definition) return {};
			if (receiver.nullable()) fail(Code::NullablePayloadAccess, name.getSpan(), "A state operation requires a non-null receiver");
			if (!b_attachedSelf || analyzer.declarations.at(opt_state->symbol).attachedState != owner)
				analyzer.requireAccess(*opt_state->symbol, context, name.getSpan());
			remember(name, opt_state->symbol->name);
		}
		return opt_state;
	}

	std::optional<Candidate> BodyChecker::initialStateTest (const TypeCheckExpression &test, const Token *state, const Symbol *definition) const {
		if (state && rp_receiverPhase == ReceiverPhase::FieldInitializer && isSelfReference(*test.operand))
			return stateTarget(selfType(), *state, *test.operand, /*allowType=*/true, definition);
		return {};
	}

	std::optional<ResolvedType> BodyChecker::stateCallReceiver (const ScopedCallExpression &call, const Symbol *&qualifier) {
		const auto *scope = dynamic_cast<const ProviderAccessExpression *>(call.receiver.get());
		if (!scope || scopeReceiver(*scope->receiver) || receiverType(*scope->receiver)) return scalar(*call.receiver);
		const CapturedOperand base{ .node = scope->receiver.get(), .value = scalarInfo(*scope->receiver), .previous = captured };
		if (base.value.fallsThrough) {
			const auto &type = base.value.types.front();
			if (const auto target = findStateTarget(type, scope->name, *scope->receiver)) {
				qualifier = target->symbol;
				return type;
			}
		}
		// An ordinary provider can itself return the object for a state call.
		BodyChecker provider = *this;
		provider.captured    = &base;
		auto result          = provider.scalar(*call.receiver);
		fs_flow              = std::move(provider.fs_flow);
		return result;
	}

	ExpressionInfo BodyChecker::stateCall (const ScopedCallExpression &call, const ResultTypes *expected) {
		const Symbol                     *qualifier    = nullptr;
		const std::optional<ResolvedType> opt_receiver = stateCallReceiver(call, qualifier);
		const Expression                 &object       = call.objectReceiver(qualifier != nullptr);
		if (!opt_receiver) {
			std::optional<BodyChecker> opt_unreachable;
			for (const CallArgument &ca_argument : call.suppliedArguments) onPath(false, opt_unreachable).scalar(*ca_argument.expression);
			return ExpressionInfo::never();
		}
		if (readOnlyDefaultRoot(object))
			fail(Code::InvalidParameterDefault, call.name.getSpan(), "A default cannot call a state method on a read-only receiver", &pd_default->name);
		if (opt_receiver->nullable()) fail(Code::NullablePayloadAccess, call.name.getSpan(), "A state call requires a non-null receiver");
		const ResolvedType    &rt_host     = rt_attachment && isSelfReference(object) ? *rt_attachment : *opt_receiver;
		const bool             scalarState = analyzer.program.numberConstraintState && analyzer.numeric(rt_host);
		std::vector<Candidate> v_methods   = analyzer.members(scalarState ? analyzer.ownerType(*analyzer.program.numberInterface) : rt_host,
		                                                      call.name.getNameKey(), SymbolKind::StateMethodContract);
		if (v_methods.empty()) fail(Code::InvalidStateTarget, call.name.getSpan(), "Unknown state method '" + call.name.getLexeme() + "'");
		if (qualifier) {
			for (Candidate &candidate : v_methods) {
				if (!candidate.dispatch) continue;
				CallDispatch      &dispatch = *candidate.dispatch;
				const StateMethod *method   = analyzer.dispatchFor(dispatch.receiver).stateTarget(dispatch.contract);
				dispatch.qualifier          = method && method->implementations.contains(qualifier) ? qualifier : nullptr;
			}
			std::erase_if(v_methods, [] (const Candidate &candidate) { return !candidate.dispatch || !candidate.dispatch->qualifier; });
			if (v_methods.empty())
				fail(Code::InvalidStateDispatch, call.name.getSpan(),
				     "State '" + qualifier->name.getLexeme() + "' does not implement '" + call.name.getLexeme() + "'", &qualifier->name);
		}
		if (scalarState && !rt_host.dependent()) {
			const auto    *name    = dynamic_cast<const NameExpression *>(&object);
			const Binding *binding = name ? local(name->name.getNameKey()) : nullptr;
			if (!binding || !binding->constrained)
				fail(Code::InvalidStateDispatch, call.name.getSpan(), "This numeric binding has no active Constrained state");
			for (Candidate &method : v_methods) method.numericLiteralContext = rt_host;
		}
		return invoke(call.name, call.getSpan(), call.suppliedArguments, v_methods, call.typeArguments ? &*call.typeArguments : nullptr, nullptr, nullptr,
		              expected);
	}

	bool BodyChecker::statePayload (const ExpressionPtr &payload, const ResolvedType &required, const TokenSpan &span, const Token &state) {
		if (required == ResolvedType(KVoid)) {
			if (payload) fail(Code::InvalidStatePayload, payload->getSpan(), "This state takes no payload", &state);
			return true;
		}
		if (!payload) fail(Code::InvalidStatePayload, span, "Missing state payload of type " + required.spelling(), &state);
		const std::optional<ResolvedType> opt_actual = scalar(*payload, &required);
		if (opt_actual && !analyzer.accepts(required, *opt_actual)) {
			fail(Code::InvalidStatePayload, payload->getSpan(),
			     std::format("State '{}' expects payload {}, received {}", state.getLexeme(), required.spelling(), opt_actual->spelling()), &state);
		}
		return opt_actual.has_value();
	}

	ExpressionInfo BodyChecker::enterState (const Candidate &state, const ExpressionPtr &payload, const TokenSpan &span) {
		if (state.symbol == analyzer.program.numberConstraintState)
			fail(Code::InvalidStateTarget, span, "Declare .constraint on the numeric binding to activate this state");
		const ResolvedType required = analyzer.substitute(analyzer.declarations.at(state.symbol).requireValueType(), state.arguments);
		const bool         b_normal = statePayload(payload, required, span, state.symbol->name);
		invalidateShared();
		return { .types = {}, .symbol = state.symbol, .fallsThrough = b_normal };
	}

	ExpressionInfo BodyChecker::stateTransition (const StateTransitionExpression &node) {
		const std::optional<ResolvedType> opt_receiver = scalar(*node.receiver);
		if (!opt_receiver) {
			std::optional<BodyChecker> opt_unreachable;
			if (node.payload) onPath(false, opt_unreachable).scalar(*node.payload);
			return ExpressionInfo::never();
		}
		if (readOnlyDefaultRoot(*node.receiver))
			fail(Code::InvalidParameterDefault, node.getSpan(), "A default cannot change the state of a read-only receiver", &pd_default->name);
		const std::optional<Candidate> state = stateTarget(*opt_receiver, node.target, *node.receiver);
		if (!state) {
			fail(Code::InvalidStateTarget, node.target.getSpan(), "Unknown state '" + node.target.getLexeme() + "'");
		}
		if (node.leavesState()) {
			if (state->symbol == analyzer.program.numberConstraintState)
				fail(Code::InvalidStateTarget, node.target.getSpan(), "The Constrained state belongs to the numeric binding");
			invalidateShared();
			return { .types = {}, .symbol = state->symbol };
		}
		return enterState(*state, node.payload, node.getSpan());
	}
}
