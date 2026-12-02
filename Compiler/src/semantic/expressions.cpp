// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Access.rst

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
void requirePresentOperand (const ResolvedType &type, const TokenSpan &use) {
	if (type.nullable() || type == ResolvedType(KNull))
		fail(Code::NullablePayloadAccess, use, std::format("Access to {} requires proof that its payload is present", type.spelling()));
}

namespace {
ExpressionInfo value (ResolvedType type, const Symbol *symbol = nullptr, const ReceiverFieldPath fieldPath = ReceiverFieldPath::None) {
	return { .types = { std::move(type) }, .symbol = symbol, .receiverFieldPath = fieldPath };
}

ResolvedType literalInteger (const IntegerLiteral &literal, const ResolvedType *expected, const bool negative, const TargetLayout layout,
                             const bool inferenceDefault) {
	const ResolvedType rt = expected && expected->integer() ? *expected : ResolvedType(KInteger);
	if (inferenceDefault || rt.dependent()) return rt;
	const bool          isUnsigned = rt.unsignedInteger();
	const unsigned      width      = rt.width ? rt.width : layout.sizeBits;
	const IntegerValue &words      = literal.value;
	const std::size_t   bits       = (words.size() - 1) * 32 + std::bit_width(words.back());
	const bool          minimum    = negative && !isUnsigned && bits == width && std::has_single_bit(words.back()) &&
	                     std::all_of(words.begin(), words.end() - 1, [] (std::uint32_t word) { return word == 0; });
	if ((negative && isUnsigned && bits) || (bits > width - (isUnsigned ? 0 : 1) && !minimum)) {
		fail(Code::IntegerRange, literal.getSpan(), "Integer literal is outside " + rt.spelling());
	}
	return rt;
}

bool numericLiteral (const Expression &expr) {
	if (dynamic_cast<const NumberLiteral *>(&expr)) {
		return true;
	}
	const auto *u = dynamic_cast<const UnaryExpression *>(&expr);
	return u && isNumericPrefix(u->op.getOperator()) && numericLiteral(*u->operand);
}

bool suppliesFloatingContext (const ResolvedType &type) {
	if (type.parameter) return type.parameter->primitiveSelf == PrimitiveFamily::Float;
	return !type.declaration && (type.name == toString(KFloat) ||
	                             (type.name == toString(KRange) && !type.arguments().empty() && suppliesFloatingContext(type.arguments().front())));
}

bool hasEqualityHint (const Expression &node) {
	return dynamic_cast<const NameExpression *>(&node) || dynamic_cast<const CallSite *>(&node) || dynamic_cast<const CastExpression *>(&node) ||
	       dynamic_cast<const IndexExpression *>(&node) || dynamic_cast<const FieldAccessExpression *>(&node) ||
	       dynamic_cast<const ProviderAccessExpression *>(&node) || dynamic_cast<const ElvisExpression *>(&node) ||
	       dynamic_cast<const GuardedAccessExpression *>(&node);
}

bool takesNumericContext (const Expression &operand) {
	if (const auto *ue_value = dynamic_cast<const UnaryExpression *>(&operand))
		return isNumericPrefix(ue_value->op.getOperator()) && takesNumericContext(*ue_value->operand);
	if (const auto *be_value = dynamic_cast<const BinaryExpression *>(&operand))
		return isNumericBinary(be_value->op.getOperator()) && (takesNumericContext(*be_value->left) || takesNumericContext(*be_value->right));
	return dynamic_cast<const NumberLiteral *>(&operand) || dynamic_cast<const IfExpression *>(&operand) || dynamic_cast<const ElvisExpression *>(&operand);
}

void mergeElementHint (std::optional<ResolvedType> &common, const std::optional<ResolvedType> &next, const TokenSpan &use, const Code code) {
	if (!next) return;
	if (common && *common != *next) {
		const ResolvedType rt_merged = refineShape(*common, *next);
		if (rt_merged != refineShape(*next, *common))
			fail(code, use, std::format("Incompatible element types {} and {}", common->spelling(), next->spelling()));
		common = rt_merged;
	} else
		common = next;
}
}

ResolvedType numericOperationType (const ResolvedType &left, const ResolvedType &right) {
	if (left == right || (!left.floating() && !right.floating())) return left;
	ResolvedType rt_result(KFloat);
	rt_result.width = std::max(left.floating() ? left.width : rt_result.width, right.floating() ? right.width : rt_result.width);
	return rt_result;
}

const ResolvedType *rangeEndpoint (const ResolvedType &type) {
	if (type.name != toString(KRange) || type.declaration || type.arguments().size() != 1) return nullptr;
	if (!type.suffixes.empty() && !(type.suffixes.size() == 1 && type.nullable())) return nullptr;
	return &type.arguments().front();
}

ElementEvidence elementEvidence (const Expression &operand) {
	if (const auto *al_literal = dynamic_cast<const ArrayLiteral *>(&operand)) {
		ElementEvidence ee_best = ElementEvidence::None;
		for (const ExpressionPtr &ep_element : al_literal->elements) ee_best = std::max(ee_best, elementEvidence(*ep_element));
		return ee_best;
	}
	if (dynamic_cast<const NullLiteral *>(&operand) || dynamic_cast<const StructLiteral *>(&operand)) return ElementEvidence::None;
	if (const auto *ue_unary = dynamic_cast<const UnaryExpression *>(&operand)) {
		if (isNumericPrefix(ue_unary->op.getOperator())) return elementEvidence(*ue_unary->operand);
	}
	if (const auto *be_binary = dynamic_cast<const BinaryExpression *>(&operand)) {
		const Operator o_operation = be_binary->op.getOperator();
		if (isNumericBinary(o_operation) || o_operation == ORange || o_operation == ORangeInclusive)
			return std::max(elementEvidence(*be_binary->left), elementEvidence(*be_binary->right));
	}
	if (const auto *ie_conditional = dynamic_cast<const IfExpression *>(&operand)) {
		const std::function<ElementEvidence(const std::vector<StatementPtr> &)> tail = [] (const std::vector<StatementPtr> &body) {
			const ExpressionStatement *es_last = body.empty() ? nullptr : dynamic_cast<const ExpressionStatement *>(body.back().get());
			return es_last ? elementEvidence(*es_last->expression) : ElementEvidence::None;
		};
		ElementEvidence ee_result = ie_conditional->otherwise ? tail(*ie_conditional->otherwise) : ElementEvidence::None;
		for (const ConditionalBranch &cb_branch : ie_conditional->branches) ee_result = std::max(ee_result, tail(cb_branch.statements));
		return ee_result;
	}
	return numericLiteral(operand) ? ElementEvidence::Literal : ElementEvidence::Typed;
}

ExpressionInfo BodyChecker::expression (const Expression &node, const ResultTypes *expected, bool discard, std::optional<FloatContext> floats,
                                        const ResolvedType *broadcast) {
	for (const CapturedOperand *operand = captured; operand; operand = operand->previous)
		if (operand->node == &node) {
			if (ef_probeConstants) ef_probeConstants->insert_or_assign(&node, operand->value);
			return operand->value;
		}
	if (!floats)
		floats = FloatContext{ .contextual = (expected && std::ranges::any_of(*expected, suppliesFloatingContext)) ||
			                             (broadcast && suppliesFloatingContext(*broadcast)) };
	ResultTypes v_scalar;
	const auto *ie_branch = dynamic_cast<const IfExpression *>(&node);
	if (broadcast && !ie_branch && !dynamic_cast<const ResultListExpression *>(&node) && !(expected && dynamic_cast<const CallSite *>(&node))) {
		v_scalar.push_back(*broadcast);
		expected = &v_scalar;
	}
	ExpressionInfo info = [&] () -> ExpressionInfo {
		if (ie_branch) return condition(*ie_branch, expected, discard, *floats, broadcast);
		if (const auto *be_operation = dynamic_cast<const BinaryExpression *>(&node)) {
			const ResolvedType *rt_hint = expected && expected->size() == 1 ? &expected->front() : nullptr;
			if (rt_hint && rt_hint->nullable()) {
				const ResolvedType rt_payload = rt_hint->element();
				return binary(*be_operation, &rt_payload, *floats);
			}
			return binary(*be_operation, rt_hint, *floats);
		}
		try {
			return infer(node, expected, discard, *floats);
		} catch (const ResultInferenceDiagnostic &) {
			throw;
		} catch (const cde::ClothDiagnostic &error) {
			if (dynamic_cast<const CallSite *>(&node) || dynamic_cast<const GuardedAccessExpression *>(&node) ||
			    dynamic_cast<const FieldAccessExpression *>(&node))
				throw IntrinsicDiagnostic(error);
			throw;
		}
	}();
	for (ResolvedType &rt_type : info.types)
		if (rt_type.parameter) rt_type = analyzer.boundShape(rt_type);
	if (validateAfter == &node && info.fallsThrough) invalidateShared();
	if (ExpressionFacts const *ef_numeric = record ? &bf_facts.expressions : ef_probeConstants)
		checkNumeric(node, info, *ef_numeric, analyzer.program.layout);
	if (record) {
		if (expected && info.fallsThrough && expected->size() == info.types.size())
			for (std::size_t i = 0; i < expected->size(); ++i) {
				if (!hasArrayShape((*expected)[i])) continue;
				const TokenSpan span = node.getSpan();
				refineShape((*expected)[i], info.arrayShapes.empty() ? info.types[i] : info.arrayShapes[i], &span);
			}
		ExpressionInfo &ei_fact = bf_facts.expressions.insert_or_assign(&node, info).first->second;
		// A guarded chain can still need the declared type on its absent path. The exiting expression itself produces no values.
		if (!ei_fact.fallsThrough) ei_fact.types.clear();
	} else if (ef_probeConstants) {
		ef_probeConstants->insert_or_assign(&node, info);
	}
	return info;
}

std::optional<ResolvedType> BodyChecker::scalar (const Expression &node, const ResolvedType *expected, const std::optional<FloatContext> floats) {
	ExpressionInfo ei_value = scalarInfo(node, expected, floats);
	if (!ei_value.fallsThrough) return std::nullopt;
	return std::move(ei_value.types.front());
}

ExpressionInfo BodyChecker::scalarInfo (const Expression &node, const ResolvedType *expected, std::optional<FloatContext> floats) {
	ResultTypes types;
	if (expected) {
		types.push_back(*expected);
	}
	const ExpressionInfo result = expression(node, expected ? &types : nullptr, false, floats);
	if (result.resultKind() == ResultKind::Empty || result.resultKind() == ResultKind::Multiple) {
		fail(result.types.empty() ? Code::VoidValue : Code::MultipleResultsInScalar, node.getSpan(), "Expected one value");
	}
	return result;
}

ResolvedType BodyChecker::recordSelf (const Expression &node) const {
	const ResolvedType rt_self = selfType();
	if (record) {
		bf_facts.expressions.insert_or_assign(&node, value(rt_self));
	}
	return rt_self;
}

ExpressionInfo BodyChecker::name (const Token &token, NameUse use) {
	const std::string &spelling = token.getNameKey();
	if (const Binding *binding = local(spelling)) {
		remember(token, *binding->name);
		if (binding->deferred) forgetMutableMetadata(fs_flow.narrowed);
		if (!binding->type) return { .types = {}, .binding = binding->name, .fallsThrough = false };
		applyWrites(*binding);
		if (binding->deferred && *binding->type == ResolvedType(KVoid)) return { .types = {}, .binding = binding->name };
		ExpressionInfo ei_read{ .types = { *binding->type }, .symbol = nullptr, .binding = binding->name };
		narrowRead(ei_read, { .root = binding->name });
		if (b_constraintCandidate && use == NameUse::Value) {
			const auto it = fs_flow.narrowed.find({ .root = binding->name, .fact = PlaceFact::ConstrainedValue });
			if (it != fs_flow.narrowed.end()) ei_read.numericConstant = it->second.number;
		}
		const auto it_metadata = fs_flow.narrowed.find({ .root = binding->name, .path = {}, .fact = PlaceFact::RepresentedType });
		// Flow-derived metadata is checked on the selected path after overload resolution.
		if (record && it_metadata != fs_flow.narrowed.end()) ei_read.representedType = it_metadata->second.type;
		const auto current = fs_flow.narrowed.find({ .root = binding->name, .path = {}, .fact = PlaceFact::CurrentShape });
		if (current != fs_flow.narrowed.end()) ei_read.arrayShapes = { refineShape(ei_read.types.front(), current->second.type) };
		return ei_read;
	}
	checkDefaultName(token);
	if (spelling == toString(KSelf)) {
		if (!owner) {
			fail(Code::ReceiverOutsideMethod, token.getSpan(), std::format("{} requires a member body", toString(KSelf)));
		}
		if (!hasInstance()) {
			fail(Code::PartialClassInstance, token.getSpan(), std::format("'{}' is unavailable before instance initialization", toString(KSelf)));
		}
		if (rp_receiverPhase == ReceiverPhase::FieldInitializer) {
			fail(Code::PartialClassInstance, token.getSpan(),
			     std::format("'{}' cannot be used as a value during field initialization", toString(KSelf)));
		}
		return value(selfType());
	}
	if (spelling == toString(KState) && owner && owner->kind == SymbolKind::State) {
		const ResolvedType rt_payload = analyzer.substitute(*analyzer.declarations.at(owner).value, m_arguments);
		if (rt_payload == ResolvedType(KVoid)) fail(Code::UnknownName, token.getSpan(), "This state has no payload to read", &owner->name);
		remember(token, owner->name);
		return value(readType({ .root = &owner->name }, rt_payload), owner);
	}
	const bool b_builtinName = isBuiltinExitName(spelling);
	if (hasInstance() && !b_builtinName) {
		const std::vector<Candidate> fields = analyzer.members(selfType(), spelling, SymbolKind::Field);
		if (!fields.empty()) {
			const Candidate &field = fields.front();
			analyzer.requireAccess(*field.symbol, context, token.getSpan());
			checkFieldRead(*field.symbol, token);
			remember(token, field.symbol->name);
			ExpressionInfo ei_field = value(analyzer.substitute(*analyzer.declarations.at(field.symbol).value, field.arguments), field.symbol,
			                                ReceiverFieldPath::Stored);
			narrowRead(ei_field, { .root = &context.name, .path = { field.symbol } });
			return ei_field;
		}
	}
	const Candidates candidates = b_builtinName ? analyzer.lookupFile(context, spelling) : analyzer.lookup(context, spelling);
	for (const Symbol *sym : candidates) {
		if (sym->kind == SymbolKind::Function) {
			if (use == NameUse::Assignment) fail(Code::ExpectedBinding, token.getSpan(), "Expected a writable binding", &sym->name);
			if (use == NameUse::Lexical) return {};
			if (candidates.size() != 1)
				fail(Code::FunctionValue, token.getSpan(), "Cannot infer a function value from overloaded name '" + token.getLexeme() + "'",
				     &sym->name);
			if (typeParameters(*sym))
				fail(Code::FunctionValue, token.getSpan(), "Cannot infer a concrete signature for generic function '" + token.getLexeme() + "'",
				     &sym->name);
			analyzer.requireAccess(*sym, context, token.getSpan());
			ResolvedType rt_function(KFn);
			ResultTypes  types         = analyzer.declarations.at(sym).parameters;
			rt_function.functionArity  = types.size();
			const ResultTypes &results = analyzer.resultsOf(*sym);
			types.insert(types.end(), results.begin(), results.end());
			analyzer.applyArguments(rt_function, std::move(types));
			remember(token, sym->name);
			return value(std::move(rt_function), sym);
		}
		if (!b_builtinName && sym->kind == SymbolKind::Type) {
			if (use == NameUse::Lexical) unknownName(token);
			fail(Code::TypeReceiverValue, token.getSpan(), "'" + token.getLexeme() + "' is a type", &sym->name);
		}
	}
	if (b_builtinName) {
		if (use == NameUse::Assignment) fail(Code::ExpectedBinding, token.getSpan(), "Expected a writable binding");
		if (use == NameUse::Lexical) return {};
		fail(Code::FunctionValue, token.getSpan(), "'" + token.getLexeme() + "' is a function");
	}
	unknownName(token);
}

bool BodyChecker::isSelfReference (const Expression &node) {
	const auto *ne_name = dynamic_cast<const NameExpression *>(&node);
	return ne_name && ne_name->name.getLexeme() == toString(KSelf);
}

bool BodyChecker::hasValueName (const Token &name) const {
	return local(name.getNameKey()) || (hasInstance() && !analyzer.members(selfType(), name.getNameKey(), SymbolKind::Field).empty());
}

std::optional<ResolvedType> BodyChecker::receiverType (const Expression &node, bool forConstruction) const {
	std::optional<ResolvedType> opt_type;
	if (const auto *tr_receiver = dynamic_cast<const TypeReceiverExpression *>(&node)) {
		try {
			opt_type = bodyType(tr_receiver->annotation, forConstruction);
		} catch (const cde::ClothDiagnostic &error) {
			throw IntrinsicDiagnostic(error);
		}
	} else if (const std::optional<Token> opt_path = typeNameCandidate(node, [&] (const Token &root) {
		           const bool b_qualified = dynamic_cast<const FieldAccessExpression *>(&node) != nullptr;
		           return (forConstruction || !hasValueName(root)) && analyzer.hasTypeName(context, root, b_qualified);
	           })) {
		try {
			opt_type = bodyType(TypeReference(*opt_path), forConstruction);
		} catch (const cde::ClothDiagnostic &error) {
			if (error.getCode() != Code::UnsupportedType) {
				throw;
			}
		}
	}
	if (opt_type && record) {
		ExpressionInfo ei_type  = value(ResolvedType(KTypeinfo), opt_type->declaration);
		ei_type.representedType = *opt_type;
		bf_facts.expressions.insert_or_assign(&node, std::move(ei_type));
	}
	return opt_type;
}

std::optional<BodyChecker::Receiver> BodyChecker::receiver (const Expression &node) {
	if (std::optional<ResolvedType> opt_type = receiverType(node)) return Receiver{ .type = std::move(*opt_type), .isType = true };
	ExpressionInfo ei_value = scalarInfo(node);
	if (ei_value.types.size() != 1) return std::nullopt;
	return Receiver{ .type         = std::move(ei_value.types.front()),
		         .fieldPath    = ei_value.receiverFieldPath,
		         .fallsThrough = ei_value.fallsThrough,
		         .represented  = ei_value.representedType };
}

ExpressionInfo BodyChecker::field (const FieldAccessExpression &node) {
	const bool                    b_self = isSelfReference(*node.receiver);
	const std::optional<Receiver> opt_receiver =
	        b_self && rp_receiverPhase == ReceiverPhase::FieldInitializer ? Receiver{ .type = recordSelf(*node.receiver) } : receiver(*node.receiver);
	if (!opt_receiver) return ExpressionInfo::never();
	const Receiver     &r_receiver = *opt_receiver;
	const ResolvedType &rt         = r_receiver.type;
	if (r_receiver.isType && !enumeration(rt)) {
		if (dynamic_cast<const TypeReceiverExpression *>(node.receiver.get()))
			fail(Code::TypeReceiverValue, node.receiver->getSpan(), "'" + rt.spelling() + "' is a type");
		fail(Code::UnknownName, node.receiver->getSpan(), "No value named '" + rt.spelling() + "' is in scope");
	}
	if (rt.nullable() || rt == ResolvedType(KNull)) {
		fail(Code::NullablePayloadAccess, node.receiver->getSpan(), std::format("Use {} to access a nullable receiver", toString(OSafeDot)));
	}
	const std::optional<ResolvedType> opt_bound = r_receiver.isType ? std::nullopt : receiverClassBound(*node.receiver, rt);
	const std::vector<Candidate>      fields =
	        analyzer.members(opt_bound ? *opt_bound : rt, node.name.getNameKey(), r_receiver.isType ? SymbolKind::EnumCase : SymbolKind::Field);
	if (fields.empty()) {
		Code dc_code = Code::InvalidStructField;
		if (enumeration(rt))
			dc_code = Code::InvalidEnumMember;
		else if (!analyzer.applicationsOf(rt, objectRoot()).empty())
			dc_code = Code::InvalidClassMember;
		else if (analyzer.referenceType(rt))
			dc_code = Code::UnknownMember;
		fail(dc_code, node.name.getSpan(), "Unknown member '" + node.name.getLexeme() + "' on " + rt.spelling());
	}
	const Candidate &member = fields.front();
	analyzer.requireAccess(*member.symbol, context, node.name.getSpan());
	ReceiverFieldPath rfp_path = r_receiver.fieldPath;
	if (b_self) {
		checkFieldRead(*member.symbol, node.name);
		rfp_path = ReceiverFieldPath::Stored;
	} else if (rfp_path != ReceiverFieldPath::None && !std::holds_alternative<const StructFieldDeclaration *>(member.symbol->declaration)) {
		rfp_path = ReceiverFieldPath::Indirect;
	}
	remember(node.name, member.symbol->name);
	ExpressionInfo ei_field = value(analyzer.substitute(*analyzer.declarations.at(member.symbol).value, member.arguments), member.symbol, rfp_path);
	ei_field.fallsThrough   = r_receiver.fallsThrough;
	if (const std::optional<TypedPlace> tp_place = locate(node)) narrowRead(ei_field, tp_place->place);
	return ei_field;
}

std::optional<Candidate> BodyChecker::stateTarget (const ResolvedType &receiver, const Token &name, const Expression &operand, bool allowType) const {
	const auto selection    = findStateTarget(receiver, name, operand);
	const bool attachedSelf = rt_attachment && isSelfReference(operand);
	if (!selection && (!allowType || !analyzer.hasTypeName(context, name)) && (attachedSelf || analyzer.hasStateName(context, name.getNameKey()))) {
		const auto &host = attachedSelf ? *rt_attachment : receiver;
		fail(Code::InvalidStateTarget, name.getSpan(), host.spelling() + " does not support state '" + name.getLexeme() + "'");
	}
	return selection;
}

std::optional<Candidate> BodyChecker::findStateTarget (const ResolvedType &receiver, const Token &name, const Expression &operand) const {
	const bool               b_attachedSelf = rt_attachment && isSelfReference(operand);
	const ResolvedType       host           = b_attachedSelf ? *rt_attachment : receiver.nullable() ? receiver.element() : receiver;
	std::optional<Candidate> opt_state;
	if (analyzer.program.numberConstraintState && (analyzer.numeric(host) || analyzer.program.isNumber(host)) &&
	    analyzer.lookupFileState(context, name.getNameKey()) == analyzer.program.numberConstraintState) {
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
		if (receiver.nullable()) fail(Code::NullablePayloadAccess, name.getSpan(), "A state operation requires a non-null receiver");
		if (!b_attachedSelf || analyzer.declarations.at(opt_state->symbol).attachedState != owner)
			analyzer.requireAccess(*opt_state->symbol, context, name.getSpan());
		remember(name, opt_state->symbol->name);
	}
	return opt_state;
}

std::optional<ResolvedType> BodyChecker::stateCallReceiver (const StateCallExpression &call, const Symbol *&qualifier) {
	const auto *scope = dynamic_cast<const ProviderAccessExpression *>(call.receiver.get());
	if (!scope || receiverType(*scope->receiver)) return scalar(*call.receiver);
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

ExpressionInfo BodyChecker::transition (const Candidate &state, const ExpressionPtr &payload, const TokenSpan &span) {
	if (state.symbol == analyzer.program.numberConstraintState)
		fail(Code::InvalidStateTarget, span, "Declare .constraint on the numeric binding to activate this state");
	const ResolvedType required = analyzer.substitute(*analyzer.declarations.at(state.symbol).value, state.arguments);
	const bool         b_normal = statePayload(payload, required, span, state.symbol->name);
	invalidateShared();
	return { .types = {}, .symbol = state.symbol, .fallsThrough = b_normal };
}

std::optional<Candidate> BodyChecker::initialStateTest (const TypeCheckExpression &test, const Token *state) const {
	if (state && rp_receiverPhase == ReceiverPhase::FieldInitializer && isSelfReference(*test.operand))
		return stateTarget(selfType(), *state, *test.operand, /*allowType=*/true);
	return {};
}

ExpressionInfo BodyChecker::typeCheck (const TypeCheckExpression &node) {
	const Token                *identifier    = node.target.getBareIdentifier();
	const bool                  b_unboundName = identifier && !analyzer.hasExplicitTypeName(context, *identifier);
	ExpressionPtr               valueTarget;
	std::optional<ResolvedType> opt_type;
	if (node.valueCandidate) {
		opt_type = receiverType(*node.valueCandidate);
		if (!opt_type) valueTarget = node.valueCandidate;
	} else if (b_unboundName && hasValueName(*identifier)) {
		valueTarget = std::make_shared<NameExpression>(*identifier);
	}
	if (valueTarget) {
		std::shared_ptr<const BinaryExpression> test = std::make_shared<BinaryExpression>(node.operand, node.op, valueTarget);
		if (record) {
			test = bf_facts.valueTests.try_emplace(&node, test).first->second;
		}
		return expression(*test);
	}
	if (const std::optional<Candidate> opt_state = initialStateTest(node, b_unboundName ? identifier : nullptr)) {
		recordSelf(*node.operand);
		return value(ResolvedType(KBoolean), opt_state->symbol);
	}
	const std::optional<ResolvedType> opt_source = scalar(*node.operand);
	if (b_unboundName && opt_source) {
		if (const std::optional<Candidate> state = stateTarget(*opt_source, *identifier, *node.operand, /*allowType=*/true)) {
			return value(ResolvedType(KBoolean), state->symbol);
		}
	}
	if (opt_source && opt_source->name == toString(KNull)) {
		fail(Code::ExplicitNullableType, node.operand->getSpan(), "A type test needs a typed operand");
	}
	const ResolvedType target = opt_type ? *opt_type : bodyType(node.target);
	if (opt_source) {
		if (const std::optional<Candidate> opt_operator = selectContext(node.op, *opt_source, target, true))
			return callOperator(*opt_operator, *node.operand, *opt_source, node.op, node.getSpan());
	}
	ExpressionInfo ei_test = opt_source ? value(ResolvedType(KBoolean), target.declaration) : ExpressionInfo::never();
	ei_test.testedType     = target;
	if (opt_source && target.objectReference()) {
		const ResolvedType &source   = *opt_source;
		const ResolvedType  payload  = source.nullable() ? source.element() : source;
		ei_test.primitiveMatchesTest = (payload.integer() || payload.floating()) && analyzer.accepts(target, payload);
	}
	return ei_test;
}

std::optional<ResolvedType> BodyChecker::elementHint (const Expression &node, FloatContext floats) {
	if (dynamic_cast<const IntegerLiteral *>(&node) || dynamic_cast<const StructLiteral *>(&node)) return {};
	if (dynamic_cast<const FloatingPointLiteral *>(&node)) return floats.contextual ? std::nullopt : std::optional{ ResolvedType(KFloat) };
	if (const auto *al_array = dynamic_cast<const ArrayLiteral *>(&node)) {
		std::optional<ResolvedType> opt_element;
		for (const ExpressionPtr &ep_part : al_array->elements)
			mergeElementHint(opt_element, elementHint(*ep_part, floats), ep_part->getSpan(), Code::InvalidArray);
		if (opt_element) opt_element->suffixes.push_back(arraySuffix(std::to_string(al_array->elements.size())));
		return opt_element;
	}
	if (const auto *ie_conditional = dynamic_cast<const IfExpression *>(&node)) {
		std::optional<ResolvedType> opt_common;
		const std::function         branch = [&] (const std::vector<StatementPtr> &statements, const Narrowing &facts) {
                        BodyChecker bc_branch      = *this;
                        bc_branch.fs_flow.narrowed = facts;
                        bc_branch.scopes.emplace_back();
                        for (const StatementPtr &sp_item : statements) {
                                if (const auto *es_tail = dynamic_cast<const ExpressionStatement *>(sp_item.get()); &sp_item == &statements.back() && es_tail)
                                        mergeElementHint(opt_common, bc_branch.elementHint(*es_tail->expression, floats), es_tail->getSpan(),
					                         Code::BranchTypeMismatch);
                                else if (!bc_branch.statement(*sp_item))
                                        break;
                        }
		};
		BodyChecker bc_test = *this;
		for (const ConditionalBranch &cb_branch : ie_conditional->branches) {
			const TestPaths tp_paths = bc_test.test(*cb_branch.condition);
			branch(cb_branch.statements, tp_paths.yes.facts);
			bc_test.fs_flow.narrowed = tp_paths.no.facts;
		}
		if (ie_conditional->otherwise) branch(*ie_conditional->otherwise, bc_test.fs_flow.narrowed);
		return opt_common;
	}
	std::optional<ResolvedType> opt_hint;
	if (const auto *be_range = dynamic_cast<const BinaryExpression *>(&node);
	    be_range && (be_range->op.getOperator() == ORange || be_range->op.getOperator() == ORangeInclusive)) {
		if (const std::optional<ExpressionInfo> opt_call = binaryOperator(*be_range, nullptr, true, {}))
			return opt_call->fallsThrough ? std::optional{ opt_call->types.front() } : std::nullopt;
		const std::optional<ResolvedType> opt_endpoint = rangeEndpointHint(*be_range->left, *be_range->right);
		if (!opt_endpoint) return {};
		ResolvedType rt_range(KRange);
		analyzer.applyArguments(rt_range, { *opt_endpoint });
		return scalar(node, &rt_range, floats);
	}
	if (const auto *ue_op = dynamic_cast<const UnaryExpression *>(&node); ue_op && isNumericPrefix(ue_op->op.getOperator())) {
		opt_hint = elementHint(*ue_op->operand, floats);
		if (!opt_hint) return {};
	} else if (const auto *be_op = dynamic_cast<const BinaryExpression *>(&node); be_op && isNumericBinary(be_op->op.getOperator())) {
		opt_hint = elementHint(*be_op->left, floats);
		if (!opt_hint) opt_hint = elementHint(*be_op->right, floats);
		if (!opt_hint) return {};
	}
	return scalar(node, opt_hint ? &*opt_hint : nullptr, floats);
}

std::optional<ResolvedType> BodyChecker::rangeEndpointHint (const Expression &start, const Expression &end) const {
	for (const Expression *ep_endpoint : { &start, &end }) {
		if (const std::optional<ResolvedType> opt_hint = comparisonHint(*ep_endpoint); opt_hint && analyzer.numeric(*opt_hint)) return opt_hint;
	}
	return {};
}

BodyChecker BodyChecker::comparisonProbe () const {
	BodyChecker bc_probe       = *this;
	bc_probe.record            = false;
	bc_probe.we_capture        = nullptr;
	bc_probe.ef_probeConstants = nullptr;
	return bc_probe;
}

std::optional<ResolvedType> BodyChecker::comparisonHint (const Expression &node, bool defaultLiterals) const {
	for (const CapturedOperand *co_value = captured; co_value; co_value = co_value->previous)
		if (co_value->node == &node)
			return co_value->value.resultKind() == ResultKind::Single ? std::optional{ co_value->value.types.front() } : std::nullopt;
	BodyChecker bc_probe = comparisonProbe();
	try {
		if (defaultLiterals) {
			bc_probe.b_inferenceDefaults = true;
			return bc_probe.scalar(node);
		}
		const std::optional<ResolvedType> opt_hint = bc_probe.elementHint(node, { .contextual = true });
		if (opt_hint && dynamic_cast<const IfExpression *>(&node)) {
			// Only a branch that reaches the comparison can supply an operand type.
			return bc_probe.scalar(node, &*opt_hint, FloatContext{ .contextual = true });
		}
		return opt_hint;
	} catch (const cde::ClothDiagnostic &error) {
		// The committed check supplies the peer's type and the effects of preceding operands.
		if (error.getCode() == Code::UnknownName) throw;
		return {};
	}
}

ExpressionInfo BodyChecker::arrayLiteralComparison (const BinaryExpression &node, const ArrayLiteral *left, const ArrayLiteral *right) {
	std::optional<ResolvedType> opt_peer;
	bool                        b_independent = false;
	if (left && right) {
		const std::optional<ResolvedType> opt_left = comparisonHint(*left), opt_right = comparisonHint(*right);
		b_independent = opt_left && opt_right && comparisonShape(*opt_left) != comparisonShape(*opt_right);
		opt_peer      = opt_left ? opt_left : opt_right;
		if (b_independent || (opt_peer && containsNullability(*opt_peer))) opt_peer.reset();
	}
	if (left && !opt_peer && !b_independent &&
	    (!right || (elementEvidence(*left) == ElementEvidence::None && elementEvidence(*right) != ElementEvidence::None))) {
		// The peer's actual overload determines its array type, including argument range checks.
		BodyChecker bc_probe = comparisonProbe();
		try {
			opt_peer = bc_probe.scalar(*node.right);
		} catch (const cde::ClothDiagnostic &) {
			// The right operand will be checked with the flow established by the left.
		}
	}

	const std::function operand = [] (BodyChecker &checker, const Expression &source, const ArrayLiteral *literal,
	                                  const std::optional<ResolvedType> &peer) {
		if (!literal || !peer || !hasArrayShape(*peer)) return checker.scalar(source);
		const ResolvedType rt_hint = comparisonShape(peer->nullable() ? peer->element() : *peer, literal);
		return checker.scalar(source, &rt_hint);
	};
	const std::optional<ResolvedType> opt_left = operand(*this, *node.left, left, opt_peer);
	std::optional<BodyChecker>        opt_unreachable;
	const std::optional<ResolvedType> opt_right =
	        operand(onPath(opt_left.has_value(), opt_unreachable), *node.right, right, opt_peer || b_independent ? opt_peer : opt_left);
	if (!opt_left || !opt_right) return ExpressionInfo::never();
	return equality(node, *opt_left, *opt_right);
}

std::optional<ExpressionInfo> BodyChecker::contextualRangeComparison (const BinaryExpression &node) {
	const std::function literal = [&] (const Expression &source, std::optional<ResolvedType> &hint) -> const BinaryExpression * {
		for (const CapturedOperand *co_value = captured; co_value; co_value = co_value->previous)
			if (co_value->node == &source) {
				if (co_value->value.resultKind() == ResultKind::Single) hint = co_value->value.types.front();
				return nullptr;
			}
		const auto *be_range = dynamic_cast<const BinaryExpression *>(&source);
		if (!be_range || (be_range->op.getOperator() != ORange && be_range->op.getOperator() != ORangeInclusive)) return nullptr;
		if (analyzer.hasOperator(be_range->op.getNameKey())) {
			BodyChecker bc_probe = comparisonProbe();
			try {
				if (const std::optional<ExpressionInfo> opt_call = bc_probe.binaryOperator(*be_range, nullptr, true, {})) {
					if (opt_call->resultKind() == ResultKind::Single) hint = opt_call->types.front();
					return nullptr;
				}
			} catch (const cde::ClothDiagnostic &) {
				// Resolve the operator with the effects of preceding operands in scope.
				return nullptr;
			}
		}
		return be_range;
	};
	std::optional<ResolvedType> opt_leftHint, opt_rightHint;
	const BinaryExpression     *be_left = literal(*node.left, opt_leftHint), *be_right = literal(*node.right, opt_rightHint);
	const Expression           *e_member = nullptr;
	std::optional<ResolvedType> opt_endpoint;
	ResolvedType                rt_range(KRange);
	if (be_left && be_right) {
		opt_endpoint = rangeEndpointHint(*be_left->left, *be_left->right);
		if (!opt_endpoint) opt_endpoint = rangeEndpointHint(*be_right->left, *be_right->right);
	} else {
		const std::function rangeHint = [&] (const Expression &source, const std::optional<ResolvedType> &hint) -> std::optional<ResolvedType> {
			if (hint && rangeEndpoint(*hint)) return hint;
			if (!dynamic_cast<const IfExpression *>(&source)) return {};
			// A conditional can need a nullable range context before its branches have a common type.
			BodyChecker bc_probe                          = comparisonProbe();
			bc_probe.b_inferenceDefaults                  = true;
			const std::optional<ResolvedType> opt_natural = bc_probe.scalar(source, rt_range.nullable() ? &rt_range : nullptr);
			return opt_natural && rangeEndpoint(*opt_natural) ? opt_natural : std::nullopt;
		};
		if (const BinaryExpression *be_literal = be_left ? be_left : be_right) {
			const Expression                 &e_peer   = be_left ? *node.right : *node.left;
			const std::optional<ResolvedType> opt_peer = comparisonHint(e_peer);
			if (const std::optional<ResolvedType> opt_range = rangeHint(e_peer, opt_peer)) {
				rt_range     = *opt_range;
				opt_endpoint = rt_range.arguments().front();
			} else {
				e_member = &e_peer;
				// The member's fixed type takes precedence over typed bounds and then literal defaults.
				opt_endpoint = opt_peer;
				for (const ExpressionPtr &ep_bound : { be_literal->left, be_literal->right })
					if (!opt_endpoint) opt_endpoint = comparisonHint(*ep_bound);
				for (const Expression *e_value : { &e_peer, be_literal->left.get(), be_literal->right.get() })
					if (!opt_endpoint) opt_endpoint = comparisonHint(*e_value, true);
				if (!opt_endpoint) opt_endpoint = ResolvedType(KInteger);
				if (!analyzer.numeric(*opt_endpoint))
					fail(Code::InvalidRangeMembership, e_peer.getSpan(), "Range membership requires a non-nullable numeric value");
			}
		} else {
			if (dynamic_cast<const NullLiteral *>(node.left.get()) || dynamic_cast<const NullLiteral *>(node.right.get())) return {};
			if (!opt_leftHint && (hasEqualityHint(*node.left) || dynamic_cast<const IfExpression *>(node.left.get())))
				opt_leftHint = comparisonHint(*node.left);
			if (!opt_rightHint && (hasEqualityHint(*node.right) || dynamic_cast<const IfExpression *>(node.right.get())))
				opt_rightHint = comparisonHint(*node.right);
			const ResolvedType *rt_left  = opt_leftHint ? rangeEndpoint(*opt_leftHint) : nullptr,
			                   *rt_right = opt_rightHint ? rangeEndpoint(*opt_rightHint) : nullptr;
			if (!rt_left && !rt_right) return {};
			rt_range                                    = rt_left ? *opt_leftHint : *opt_rightHint;
			opt_endpoint                                = rt_range.arguments().front();
			const Expression                  &e_peer   = rt_left ? *node.right : *node.left;
			const std::optional<ResolvedType> &opt_hint = rt_left ? opt_rightHint : opt_leftHint;
			if (const std::optional<ResolvedType> opt_range = rangeHint(e_peer, opt_hint ? opt_hint : comparisonHint(e_peer))) {
				if (opt_range->nullable()) rt_range = *opt_range;
			} else
				e_member = &e_peer;
		}
	}

	if (opt_endpoint) analyzer.applyArguments(rt_range, { *opt_endpoint });
	std::exception_ptr  ex_bound;
	const std::function operand = [&] (BodyChecker &checker, const Expression &source, const BinaryExpression *range) -> std::optional<ResolvedType> {
		if (range && e_member) {
			ExpressionInfo ei_range;
			try {
				ei_range = checker.rangeValue(*range, &*opt_endpoint, Code::InvalidRangeMembership);
			} catch (const cde::ClothDiagnostic &error) {
				if (!contextualFailure(error)) throw;
				// Check in source order, but diagnose the membership value before a mistyped bound.
				ex_bound = std::current_exception();
				return {};
			}
			if (ExpressionFacts *ef_body = checker.record ? &checker.bf_facts.expressions : checker.ef_probeConstants)
				ef_body->insert_or_assign(range, ei_range);
			return ei_range.fallsThrough ? std::optional{ ei_range.types.front() } : std::nullopt;
		}
		const ResolvedType *rt_hint = opt_endpoint ? (&source == e_member ? &*opt_endpoint : &rt_range) : nullptr;
		return checker.scalar(source, rt_hint, FloatContext{ .contextual = true });
	};
	const std::optional<ResolvedType> opt_left = operand(*this, *node.left, be_left);
	if (!opt_endpoint && opt_left && rangeEndpoint(*opt_left)) {
		opt_endpoint = *rangeEndpoint(*opt_left);
		analyzer.applyArguments(rt_range, { *opt_endpoint });
	}
	std::optional<BodyChecker>        opt_unreachable;
	const std::optional<ResolvedType> opt_right = operand(onPath(opt_left.has_value(), opt_unreachable), *node.right, be_right);
	if (ex_bound) {
		if (const std::optional<ResolvedType> &opt_member = be_left ? opt_right : opt_left) requireRangeMember(*e_member, *opt_member, *opt_endpoint);
		std::rethrow_exception(ex_bound);
	}
	if (!opt_left || !opt_right) return ExpressionInfo::never();
	return equality(node, *opt_left, *opt_right);
}

ExpressionInfo BodyChecker::rangeValue (const BinaryExpression &node, const ResolvedType *endpoint, const Code code) {
	std::optional<ResolvedType> required      = endpoint ? std::optional{ *endpoint } : rangeEndpointHint(*node.left, *node.right);
	const std::function         checkEndpoint = [&] (BodyChecker &checker, const Expression &operand) {
                const std::optional<ResolvedType> type = checker.scalar(operand, required ? &*required : nullptr, FloatContext{ .contextual = true });
                if (!required) required = type;
                if (type && (!analyzer.numeric(*type) || *type != required)) fail(code, operand.getSpan(), "Range endpoints require one exact numeric type");
                if (const ExpressionFacts *ef_numeric = checker.record ? &checker.bf_facts.expressions : checker.ef_probeConstants;
                    !b_inferenceDefaults && ef_numeric && type && type->floating())
                        requireFinite(operand, *ef_numeric, code);
                return type.has_value();
	};
	const bool                 b_start = checkEndpoint(*this, *node.left);
	std::optional<BodyChecker> unreachable;
	const bool                 b_end = checkEndpoint(onPath(b_start, unreachable), *node.right);
	if (!b_start || !b_end) return ExpressionInfo::never();
	ResolvedType rt_range(KRange);
	analyzer.applyArguments(rt_range, { *required });
	return { .types = { std::move(rt_range) }, .range = RangeOperation::Construct };
}

ExpressionInfo BodyChecker::elvis (const ElvisExpression &node, const ResultTypes *expected, FloatContext floats) {
	const ResolvedType *rt_expected   = expected && expected->size() == 1 && !expected->front().name.empty() ? &expected->front() : nullptr;
	const bool          b_nullLiteral = dynamic_cast<const NullLiteral *>(node.left.get()) != nullptr;
	if (b_nullLiteral && !rt_expected) {
		const ExpressionInfo ei_fallback = scalarInfo(*node.fallback, nullptr, floats);
		if (!ei_fallback.fallsThrough || ei_fallback.types.front() == ResolvedType(KNull))
			fail(Code::ExplicitNullableType, node.getSpan(), "The fallback must supply a nullable payload type");
		ResolvedType rt_nullable = ei_fallback.types.front();
		if (!rt_nullable.nullable()) rt_nullable.suffixes.emplace_back(toString(OQuestion));
		scalar(*node.left, &rt_nullable);
		return { .types = ei_fallback.types, .representedType = record ? ei_fallback.representedType : std::nullopt };
	}
	std::optional<ResolvedType> opt_context;
	if (rt_expected) {
		opt_context = *rt_expected;
		if (!opt_context->nullable()) opt_context->suffixes.emplace_back(toString(OQuestion));
	}
	const ExpressionInfo ei_left = scalarInfo(*node.left, opt_context ? &*opt_context : nullptr, floats);
	if (!ei_left.fallsThrough) {
		std::optional<BodyChecker> opt_unreachable;
		onPath(false, opt_unreachable).scalar(*node.fallback, rt_expected, floats);
		return ExpressionInfo::never();
	}
	ResolvedType                    rt      = ei_left.types.front();
	const std::optional<TypedPlace> tp_left = locate(*node.left);
	if (!rt.nullable() && tp_left && tp_left->type.nullable()) rt = tp_left->type;
	if (!rt.nullable()) {
		fail(Code::InvalidElvis, node.op.getSpan(), std::format("Left operand of {} must be nullable", toString(OElvis)));
	}
	const ResolvedType rt_element = rt.element();
	if (rt_element.floating()) floats = { .contextual = true, .type = rt_element };
	BodyChecker bc_missing   = *this;
	bc_missing.fs_flow.exits = {};
	if (tp_left && tp_left->place.stable()) forgetPresence(bc_missing.fs_flow.narrowed, tp_left->place);
	if (!ei_left.types.front().nullable()) bc_missing.we_capture = nullptr;
	const ExpressionInfo ei_fallback = bc_missing.scalarInfo(*node.fallback, rt_expected && rt_expected->nullable() ? &rt : &rt_element, floats);
	if (b_nullLiteral) {
		mergeExits(fs_flow.exits, bc_missing.fs_flow.exits);
		fs_flow.narrowed = std::move(bc_missing.fs_flow.narrowed);
		if (!ei_fallback.fallsThrough) return { .types = { rt_element }, .fallsThrough = false };
	} else if (ei_left.types.front().nullable()) {
		assumePresent(*node.left);
		mergeExits(fs_flow.exits, bc_missing.fs_flow.exits);
		if (ei_fallback.fallsThrough) intersect(fs_flow.narrowed, bc_missing.fs_flow.narrowed);
	}
	ExpressionInfo ei_result = value(rt_element);
	if (ei_fallback.fallsThrough && !analyzer.accepts(rt_element, ei_fallback.types.front())) {
		if (!analyzer.accepts(rt, ei_fallback.types.front()))
			fail(Code::InvalidElvis, node.fallback->getSpan(), "Fallback requires " + rt_element.spelling() + " or " + rt.spelling());
		ei_result.types = { rt };
	}
	if (record) {
		if (b_nullLiteral)
			ei_result.representedType = ei_fallback.representedType;
		else if (!ei_fallback.fallsThrough || ei_left.representedType == ei_fallback.representedType)
			ei_result.representedType = ei_left.representedType;
	}
	return ei_result;
}

void BodyChecker::numericPeers (const Expression &node, NumericPeers &peers, bool contextualFloat) {
	if (peers.integer && peers.floating) return;
	std::optional<ResolvedType> opt_type;
	for (const CapturedOperand *co_operand = captured; co_operand; co_operand = co_operand->previous)
		if (co_operand->node == &node && co_operand->value.types.size() == 1) opt_type = co_operand->value.types.front();
	if (!opt_type) {
		if (const auto *be_op = dynamic_cast<const BinaryExpression *>(&node)) {
			if (!isNumericBinary(be_op->op.getOperator())) return;
			const OperandProbe *op_cached = nullptr;
			if (operatorProbes && !captured && !b_inferenceDefaults) {
				const auto it_probe = operatorProbes->find(&node);
				if (it_probe != operatorProbes->end() && it_probe->second.before == fs_flow) op_cached = &it_probe->second;
			}
			if (op_cached) {
				if (op_cached->overloaded) opt_type = op_cached->type;
			} else if (const std::optional<ExpressionInfo> opt_overload = binaryOperator(*be_op, nullptr, true, {});
			           opt_overload && opt_overload->types.size() == 1) {
				opt_type = opt_overload->types.front();
			}
			if (!opt_type) {
				numericPeers(*be_op->left, peers, contextualFloat);
				numericPeers(*be_op->right, peers, contextualFloat);
				return;
			}
		} else if (const auto *ue_op = dynamic_cast<const UnaryExpression *>(&node)) {
			if (!isNumericPrefix(ue_op->op.getOperator())) return;
			if (analyzer.hasOperator(ue_op->op.getNameKey()) && elementEvidence(*ue_op->operand) == ElementEvidence::Typed) {
				const ExpressionInfo ei_result = scalarInfo(node);
				if (ei_result.symbol && ei_result.types.size() == 1) opt_type = ei_result.types.front();
			}
			if (!opt_type) {
				numericPeers(*ue_op->operand, peers, contextualFloat);
				return;
			}
		} else if (dynamic_cast<const NameExpression *>(&node) || dynamic_cast<const CastExpression *>(&node) ||
		           dynamic_cast<const CallSite *>(&node) || dynamic_cast<const IndexExpression *>(&node) ||
		           dynamic_cast<const FieldAccessExpression *>(&node) || dynamic_cast<const ProviderAccessExpression *>(&node))
			opt_type = scalar(node);
	}
	if (!opt_type) return;
	if (!peers.integer && opt_type->integer()) peers.integer = *opt_type;
	if (!peers.floating && opt_type->floating() && (contextualFloat || opt_type->parameter)) peers.floating = *opt_type;
}

ExpressionInfo BodyChecker::binary (const BinaryExpression &node, const ResolvedType *expected, const FloatContext &floats, bool allowContexts) {
	// Candidate selection and numeric peer discovery share natural operand types for this expression.
	OperatorProbes m_probes;

	struct ProbeScope {
		OperatorProbes *&active;
		OperatorProbes  *previous;

		~ProbeScope () {
			active = previous;
		}
	} const scope{ .active = operatorProbes, .previous = operatorProbes };

	if (!operatorProbes) operatorProbes = &m_probes;
	if (const std::optional<ExpressionInfo> opt_call = binaryOperator(node, expected, allowContexts, floats)) return *opt_call;
	return builtinBinary(node, expected, floats);
}

ExpressionInfo BodyChecker::logical (const BinaryExpression &node, const std::optional<Candidate> &leftContext, const std::optional<Candidate> &rightContext) {
	const ResolvedType boolean(KBoolean);
	ExpressionInfo     result{ .types = {}, .shortCircuit = true };
	const auto         operand = [&] (BodyChecker &checker, const Expression &source, const std::optional<Candidate> &context,
                                  std::optional<OperatorSelection> &selection) {
                ExpressionInfo info = checker.testOperand(source);
                if (info.fallsThrough && context) {
                        info           = checker.callOperator(*context, source, info.types.front(), node.op, node.getSpan());
                        selection      = OperatorSelection{ .symbol = info.symbol, .instance = info.instance };
                        checker.e_test = nullptr;
                }
                if (info.fallsThrough) {
                        requirePresentOperand(info.types.front(), source.getSpan());
                        if (info.types.front() != boolean)
                                fail(Code::BinaryOperands, node.op.getSpan(),
				             std::format("Operator '{}' requires {} operands", node.op.getLexeme(), toString(KBoolean)));
                }
                return checker.splitTest(source, info);
	};
	TestPaths   tp_left     = operand(*this, *node.left, leftContext, result.leftContext);
	const bool  b_and       = node.op.getOperator() == OAnd;
	TestPath   &tp_evaluate = b_and ? tp_left.yes : tp_left.no;
	TestPath   &tp_skip     = b_and ? tp_left.no : tp_left.yes;
	BodyChecker bc_right    = *this;
	bc_right.fs_flow        = { .narrowed = tp_evaluate.facts, .exits = {} };
	if (!tp_evaluate.reachable) bc_right.we_capture = nullptr;
	TestPaths tp_right = operand(bc_right, *node.right, rightContext, result.rightContext);
	if (tp_evaluate.reachable) {
		mergeExits(fs_flow.exits, bc_right.fs_flow.exits);
		const TestPath &tp_short = b_and ? tp_right.no : tp_right.yes;
		if (!tp_skip.reachable)
			tp_skip = tp_short;
		else if (tp_short.reachable)
			intersect(tp_skip.facts, tp_short.facts);
	}
	TestPath &tp_result = b_and ? tp_right.yes : tp_right.no;
	tp_result.reachable &= tp_evaluate.reachable;
	tp_evaluate = std::move(tp_result);
	std::optional<Narrowing> opt_after;
	if (tp_left.yes.reachable) opt_after = tp_left.yes.facts;
	if (tp_left.no.reachable) join(opt_after, tp_left.no.facts);
	e_test              = &node;
	tp_test             = std::move(tp_left);
	result.fallsThrough = opt_after.has_value();
	if (opt_after) {
		fs_flow.narrowed = std::move(*opt_after);
		result.types     = { boolean };
	}
	return result;
}

ExpressionInfo BodyChecker::builtinBinary (const BinaryExpression &node, const ResolvedType *expected, FloatContext floats) {
	const Operator o_operation = node.op.getOperator();
	if (o_operation == OElvis) {
		const ResultTypes v_hint = expected ? ResultTypes{ *expected } : ResultTypes{};
		return elvis({ node.left, node.op, node.right }, expected ? &v_hint : nullptr, floats);
	}
	if (o_operation == OAnd || o_operation == OOr) return logical(node);
	if (o_operation == ORange || o_operation == ORangeInclusive)
		return rangeValue(node, expected ? rangeEndpoint(*expected) : nullptr, Code::InvalidRangeValue);
	const bool equality = o_operation == OEqual || o_operation == ONotEqual || o_operation == OColon || node.op.getLexeme() == toString(KIs);
	if (equality) {
		try {
			if (const std::optional<ExpressionInfo> opt_range = contextualRangeComparison(node)) return *opt_range;
		} catch (const cde::ClothDiagnostic &error) {
			// A range comparison owns its numeric contract, including inside an overload trial.
			throw IntrinsicDiagnostic(error);
		}
		const auto *al_left = dynamic_cast<const ArrayLiteral *>(node.left.get()), *al_right = dynamic_cast<const ArrayLiteral *>(node.right.get());
		if ((al_left || al_right) && isEquality(o_operation) && !dynamic_cast<const NullLiteral *>(node.left.get()) &&
		    !dynamic_cast<const NullLiteral *>(node.right.get()))
			return arrayLiteralComparison(node, al_left, al_right);
	}
	const bool   compare = isComparison(o_operation);
	NumericPeers np_peers;
	if (takesNumericContext(*node.left) || takesNumericContext(*node.right)) {
		BodyChecker bc_probe = *this;
		bc_probe.record      = false;
		bc_probe.we_capture  = nullptr;
		for (const ExpressionPtr &ep_operand : { node.left, node.right }) {
			try {
				bc_probe.numericPeers(*ep_operand, np_peers, floats.contextual);
			} catch (const cde::ClothDiagnostic &) {
				// An operand can depend on effects of its predecessor. Check it with its actual incoming flow below.
			}
		}
	}
	if (!compare && expected && expected->integer() && !np_peers.integer) np_peers.integer = *expected;
	if (np_peers.floating)
		floats.type = np_peers.floating;
	else if (floats.contextual && !floats.type && !compare && expected && expected->floating())
		floats.type = *expected;
	const std::optional<ResolvedType> opt_numeric = np_peers.integer ? np_peers.integer : floats.type;
	std::optional<ResolvedType>       opt_hint    = opt_numeric;
	if (equality && numericLiteral(*node.left) && hasEqualityHint(*node.right)) {
		if (const std::optional<ResolvedType> opt_peer = comparisonHint(*node.right); opt_peer && opt_peer->nullable()) opt_hint = opt_peer;
	}
	const std::optional<ResolvedType> opt_left = scalar(*node.left, opt_hint ? &*opt_hint : nullptr, floats);
	std::optional<BodyChecker>        opt_unreachable;
	opt_hint = opt_numeric;
	if (equality && opt_left && !analyzer.numeric(*opt_left) && !rangeEndpoint(*opt_left) && !dynamic_cast<const NullLiteral *>(node.right.get()))
		opt_hint = hasArrayShape(*opt_left) ? comparisonShape(opt_left->nullable() ? opt_left->element() : *opt_left) : *opt_left;
	const std::optional<ResolvedType> opt_right =
	        onPath(opt_left.has_value(), opt_unreachable).scalar(*node.right, opt_hint ? &*opt_hint : nullptr, floats);
	if (!opt_left || !opt_right) return ExpressionInfo::never();
	const ResolvedType &left = *opt_left, &right = *opt_right;
	if (isEquality(o_operation) || equality) return this->equality(node, left, right);
	if (o_operation == OPlus && left == ResolvedType(KString) && right == left) {
		return value(left);
	}
	if (left.nullable() || right.nullable()) fail(Code::NullablePayloadAccess, node.op.getSpan(), "This operation requires a present value");
	const bool b_integerOnly = o_operation == OAmpersand;
	const bool b_numeric     = b_integerOnly ? left.integer() && right.integer() : analyzer.numeric(left) && analyzer.numeric(right);
	if (!b_numeric || ((left.parameter || right.parameter) && left != right)) {
		if (!analyzer.members(left, node.op.getNameKey(), SymbolKind::Operator).empty() ||
		    !analyzer.members(right, node.op.getNameKey(), SymbolKind::Operator).empty())
			fail(Code::OperatorMatch, node.op.getSpan(), "No matching overload for operator '" + node.op.getLexeme() + "'");
		fail(Code::BinaryOperands, node.op.getSpan(),
		     std::format("Operator '{}' requires {} operands", node.op.getLexeme(), b_integerOnly ? "integer" : "numeric"));
	}
	if (o_operation == OMulMul && left.integer() && right.integer()) {
		const auto *exponent = dynamic_cast<const UnaryExpression *>(node.right.get());
		if (const IntegerLiteral *magnitude = exponent ? dynamic_cast<const IntegerLiteral *>(exponent->operand.get()) : nullptr;
		    magnitude && exponent->op.getOperator() == OMinus && (magnitude->value.size() != 1 || magnitude->value.front()))
			fail(Code::NegativeExponent, exponent->getSpan(), "An integer exponent must be nonnegative");
	}
	if (left.integer() && right.integer() && left != right) {
		fail(Code::MixedIntegers, node.op.getSpan(), "Integer operand types must match");
	}
	const ResolvedType rt_common = numericOperationType(left, right);
	if (compare) return { .types = { ResolvedType(KBoolean) }, .comparisonType = rt_common };
	return value(rt_common);
}

std::vector<Candidate> BodyChecker::callCandidates (const CallExpression &node) const {
	checkDefaultName(node.name);
	if (const Binding *b_local = local(node.name.getNameKey()))
		fail(Code::NotCallable, node.name.getSpan(), "Local binding '" + node.name.getLexeme() + "' is not callable", b_local->name);
	std::vector<Candidate> group;
	// The built-in exit occupies the lexical function namespace.
	const bool b_builtinName = isBuiltinExitName(node.name.getNameKey());
	if (!b_builtinName && owner && owner->kind == SymbolKind::State) {
		group = analyzer.members(analyzer.substitute(analyzer.ownerType(*owner), m_arguments), node.name.getNameKey(), SymbolKind::Method,
		                         MemberLookup::CallContract);
		for (Candidate &c_method : group) c_method.arguments.insert(m_arguments.begin(), m_arguments.end());
	}
	if (!b_builtinName && hasInstance() && group.empty()) {
		group = analyzer.members(selfType(), node.name.getNameKey(), SymbolKind::Method, MemberLookup::CallContract);
	}
	if (!group.empty()) checkValidatorReceiver(nullptr, node.getSpan());
	if (!group.empty() && rp_receiverPhase == ReceiverPhase::FieldInitializer) {
		fail(Code::PartialClassInstance, node.name.getSpan(), std::format("Methods on '{}' require a fully initialized instance", toString(KSelf)));
	}
	if (!group.empty() && pd_default) {
		fail(Code::InvalidParameterDefault, node.name.getSpan(), "A default cannot call a method on its receiver", &pd_default->name);
	}
	if (group.empty()) {
		const Candidates candidates = !b_builtinName && hasInstance() ? analyzer.lookup(context, node.name.getNameKey()) :
		                                                                analyzer.lookupFile(context, node.name.getNameKey());
		for (const Symbol *sym : candidates) {
			if (sym->kind == SymbolKind::Function) {
				group.push_back({ .symbol = sym });
			}
		}
		if (group.empty() && !b_builtinName && !candidates.empty()) {
			fail(Code::NotCallable, node.name.getSpan(), "'" + node.name.getLexeme() + "' is not callable", &candidates.front()->name);
		}
	}
	return group;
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
		continues &= onPath(continues, unreachable).checkArgument(*node.suppliedArguments[i].expression, parameters[i], true);
	if (continues) invalidateShared();
	const auto results = type.functionResults();
	return { .types = ResultTypes(results.begin(), results.end()), .callsLocal = true, .fallsThrough = continues };
}

ExpressionInfo BodyChecker::call (const CallExpression &node, const ResultTypes *expected) {
	if (const Binding *binding = local(node.name.getNameKey())) return callLocal(node, *binding);
	const std::vector<Candidate> group         = callCandidates(node);
	const auto                  *typeArguments = node.typeArguments ? &*node.typeArguments : nullptr;
	if (group.empty() && isBuiltinExitName(node.name.getNameKey())) return exitCall(node, typeArguments);
	if (group.empty() && node.typeArguments) checkTypeArguments(*node.typeArguments);
	const auto console      = [&] (const Candidate &candidate) { return analyzer.consoleOverload(*candidate.symbol); };
	const bool consoleOnly  = !group.empty() && std::ranges::all_of(group, console);
	const auto checkConsole = [&] {
		const auto arity              = [&] (const Candidate &candidate) { return analyzer.declarations.at(candidate.symbol).parameters.size(); };
		const auto [minimum, maximum] = std::ranges::minmax(group | std::views::transform(arity));
		checkPositionalArguments(node, nullptr, minimum, maximum);
	};
	if (consoleOnly) checkConsole();
	ExpressionInfo ei_call = invoke(node.name, node.getSpan(), node.suppliedArguments, group, typeArguments, nullptr, nullptr, expected);
	if (!consoleOnly && analyzer.consoleOverload(*ei_call.symbol)) checkConsole();
	if (ei_call.fallsThrough && ei_call.symbol->kind == SymbolKind::Method && owner && owner->kind == SymbolKind::Type &&
	    dynamic_cast<const StructDeclaration *>(std::get<const TypeDeclaration *>(owner->declaration)))
		invalidate({ .root = &context.name }, true);
	return ei_call;
}

void BodyChecker::unknownMember (const MemberCallExpression &call, std::string_view receiver) const {
	if (call.typeArguments) checkTypeArguments(*call.typeArguments);
	checkArgumentNames(call, 0);
	fail(Code::UnknownMember, call.name.getSpan(), std::format("Unknown method '{}' on {}", call.name.getLexeme(), receiver));
}

ExpressionInfo BodyChecker::memberCall (const MemberCallExpression &node, const ResultTypes *expected) {
	const ExpressionInfo    ei_receiver = scalarInfo(*node.receiver);
	const TypeArgumentList *tal_types   = node.typeArguments ? &*node.typeArguments : nullptr;
	if (auto numeric = numericMethodCall(node, ei_receiver, expected)) return std::move(*numeric);
	if (auto text = textMethodCall(node, ei_receiver, expected)) return std::move(*text);
	const std::optional<ArrayMutation> opt_mutation = arrayMutationNamed(node.name.getNameKey());
	if (!ei_receiver.fallsThrough) {
		if (!opt_mutation) unknownMember(node, "a non-returning receiver");
		ResolvedType rt_array(KInteger);
		rt_array.suffixes.push_back(arraySuffix());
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
	if (v_methods.empty()) unknownMember(node, rt_receiver.spelling());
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

ExpressionInfo BodyChecker::cast (const CastExpression &node) {
	if (node.target.getSpelling() == toString(KVoid)) {
		const ExpressionInfo ei_operand = expression(*node.operand, nullptr, true);
		return ei_operand.fallsThrough ? ExpressionInfo{} : ExpressionInfo::never();
	}
	const ExpressionInfo ei_operand = scalarInfo(*node.operand);
	if (const Token *id = node.target.getBareIdentifier(); ei_operand.fallsThrough && id && !analyzer.hasExplicitTypeName(context, *id)) {
		if (const std::optional<Candidate> state = stateTarget(ei_operand.types.front(), *id, *node.operand, /*allowType=*/true)) {
			if (readOnlyDefaultRoot(*node.operand))
				fail(Code::InvalidParameterDefault, node.getSpan(), "A default cannot change the state of a read-only receiver",
				     &pd_default->name);
			return transition(*state, nullptr, node.getSpan());
		}
	}
	const ResolvedType to = bodyType(node.target);
	if (!ei_operand.fallsThrough) return ExpressionInfo::never();
	const ResolvedType &from = ei_operand.types.front();
	if (const std::optional<Candidate> opt_cast = selectContext(node.op, from, to, true)) {
		ExpressionInfo ei_cast = callOperator(*opt_cast, *node.operand, from, node.op, node.getSpan());
		require(ei_cast.types, { to }, node.getSpan(), Code::InvalidCast);
		ei_cast.types = { to };
		return ei_cast;
	}
	if ((from.nullable() || from.name == toString(KNull)) && !to.nullable()) {
		fail(Code::NullablePayloadAccess, node.getSpan(), "A nullable value needs a null check before casting");
	}
	const ResolvedType source = from.nullable() ? from.element() : from, target = to.nullable() ? to.element() : to;
	const bool ordinal = source.declaration && dynamic_cast<const EnumDeclaration *>(std::get<const TypeDeclaration *>(source.declaration->declaration)) &&
	                     target == ResolvedType(KInteger);
	if (!(analyzer.numeric(source) && analyzer.numeric(target)) && !ordinal && !analyzer.accepts(to, from)) {
		fail(Code::InvalidCast, node.getSpan(), "Cannot cast " + from.spelling() + " to " + to.spelling());
	}
	return { .types = { to }, .representedType = to == ResolvedType(KTypeinfo) ? ei_operand.representedType : std::nullopt };
}

ExpressionInfo BodyChecker::infer (const Expression &node, const ResultTypes *expected, bool discard, FloatContext floats) {
	const ResolvedType         *hint = expected && expected->size() == 1 ? &expected->front() : nullptr;
	std::optional<ResolvedType> payload;
	if (hint && hint->nullable()) {
		payload = hint->element();
		hint    = &*payload;
	}
	if (const auto *n = dynamic_cast<const NameExpression *>(&node)) {
		return name(n->name);
	}
	if (const auto *n = dynamic_cast<const IntegerLiteral *>(&node)) {
		return value(literalInteger(*n, hint, false, analyzer.program.layout, b_inferenceDefaults));
	}
	if (const auto *n = dynamic_cast<const FloatingPointLiteral *>(&node)) {
		ResolvedType rt(KFloat);
		if (floats.type)
			rt = *floats.type;
		else if (floats.contextual && hint && hint->floating())
			rt = *hint;
		if (!b_inferenceDefaults && !rt.dependent() && !std::isfinite(floatingLiteral(n->value, rt.width))) {
			fail(Code::FloatRange, node.getSpan(), "Floating-point literal is outside " + rt.spelling());
		}
		return value(rt);
	}
	if (const auto *bl_literal = dynamic_cast<const BooleanLiteral *>(&node)) {
		return { .types = { ResolvedType(KBoolean) }, .numericConstant = IntegerConstant{ .magnitude = { bl_literal->value } } };
	}
	if (dynamic_cast<const CharacterLiteral *>(&node)) {
		return value(ResolvedType(KCharacter));
	}
	if (dynamic_cast<const StringLiteral *>(&node)) {
		return value(ResolvedType(KString));
	}
	if (dynamic_cast<const NullLiteral *>(&node)) {
		return value(payload ? expected->front() : ResolvedType(KNull));
	}
	if (const auto *n = dynamic_cast<const InterpolatedString *>(&node)) {
		bool                       b_continues = true;
		std::optional<BodyChecker> opt_unreachable;
		for (std::size_t i = 0; i < n->parts.size(); ++i) {
			const ExpressionPtr              &part     = n->parts[i];
			BodyChecker                      &bc_part  = onPath(b_continues, opt_unreachable);
			const std::optional<ResolvedType> opt_part = bc_part.scalar(*part);
			if (opt_part && i % 2 == 1) {
				if (!bc_part.bindText(*part, *opt_part))
					fail(Code::UnsupportedInterpolationType, part->getSpan(), "No text conversion for " + opt_part->spelling());
			}
			b_continues &= opt_part.has_value();
		}
		return b_continues ? value(ResolvedType(KString)) : ExpressionInfo::never();
	}
	if (const auto *n = dynamic_cast<const ResultListExpression *>(&node)) {
		ResultTypes                              v_values, shapes;
		std::vector<std::optional<ResolvedType>> v_metadata;
		std::optional<BodyChecker>               opt_unreachable;
		for (std::size_t st_slot = 0; st_slot < n->values.size(); ++st_slot) {
			BodyChecker        &bc_operand = onPath(v_values.size() == st_slot, opt_unreachable);
			const ResolvedType *rt_slot    = expected && st_slot < expected->size() ? &(*expected)[st_slot] : nullptr;
			const FloatContext  fc_slot    = !rt_slot || suppliesFloatingContext(*rt_slot) ? floats : FloatContext{};
			ExpressionInfo      ei_value   = bc_operand.scalarInfo(*n->values[st_slot], rt_slot, fc_slot);
			if (ei_value.fallsThrough) {
				shapes.push_back(shapeOf(*n->values[st_slot], ei_value.types.front()));
				v_metadata.push_back(ei_value.representedType);
				v_values.push_back(std::move(ei_value.types.front()));
			}
		}
		if (v_values.size() != n->values.size()) return ExpressionInfo::never();
		if (!std::ranges::any_of(v_values, hasArrayShape)) shapes.clear();
		if (std::ranges::none_of(v_metadata, &std::optional<ResolvedType>::has_value)) v_metadata.clear();
		return { .types = std::move(v_values), .arrayShapes = std::move(shapes), .representedResults = std::move(v_metadata) };
	}
	if (const auto *n = dynamic_cast<const ArrayLiteral *>(&node)) {
		std::optional<ResolvedType> elem;
		if (hint && hint->array()) {
			const std::string &extent = hint->suffixes.back();
			if (extent != arraySuffix() && extent != arraySuffix(std::to_string(n->elements.size())))
				fail(Code::InvalidArray, node.getSpan(), "Array literal length does not match " + hint->spelling());
			elem = hint->element();
		}
		if (!elem) {
			BodyChecker bc_probe = *this;
			bc_probe.record      = false;
			bc_probe.we_capture  = nullptr;
			for (const ExpressionPtr &ep_part : n->elements)
				mergeElementHint(elem, bc_probe.elementHint(*ep_part, floats), ep_part->getSpan(), Code::InvalidArray);
			if (elem) checkInferredBinding(*elem, node.getSpan());
		}
		if ((n->elements.empty() && !elem) || (elem && elem->name == toString(KNull))) {
			fail(Code::InvalidArray, node.getSpan(), "Array literal needs an element type");
		}
		bool                        b_continues = true;
		std::optional<ResolvedType> shape       = elem;
		std::optional<BodyChecker>  opt_unreachable;
		for (const ExpressionPtr &part : n->elements) {
			BodyChecker                      &bc_part = onPath(b_continues, opt_unreachable);
			const std::optional<ResolvedType> actual  = bc_part.scalar(*part, elem ? &*elem : nullptr, floats);
			b_continues &= actual.has_value();
			if (!actual) continue;
			if (!elem) {
				elem  = *actual;
				shape = bc_part.shapeOf(*part, *actual);
			}
			const TokenSpan span = part->getSpan();
			requireStoredValue(*elem, *actual, span, Code::InvalidArray);
			*elem  = refineShape(*elem, *actual, &span);
			*shape = refineShape(*shape, bc_part.shapeOf(*part, *actual), &span);
		}
		if (!b_continues || !elem) return ExpressionInfo::never();
		const std::string outer = arraySuffix(std::to_string(n->elements.size()));
		elem->suffixes.push_back(outer);
		shape->suffixes.push_back(outer);
		if (record && !elem->dependent()) analyzer.useArrayLiteral(*elem, *n);
		return { .types = { *elem }, .arrayShapes = { *shape } };
	}
	if (const auto *n = dynamic_cast<const StructLiteral *>(&node)) {
		const StructDeclaration *td =
		        hint && hint->declaration && hint->declaration->kind == SymbolKind::Type && hint->suffixes.empty() ?
		                dynamic_cast<const StructDeclaration *>(std::get<const TypeDeclaration *>(hint->declaration->declaration)) :
		                nullptr;
		if (!td || td->fields.size() != n->fields.size()) {
			fail(Code::InvalidStructLiteral, node.getSpan(), "Struct literal needs a matching struct type and field count");
		}
		bool                       b_continues = true;
		std::optional<BodyChecker> opt_unreachable;
		for (std::size_t i = 0; i < n->fields.size(); ++i) {
			const Candidate member = analyzer.members(*hint, td->fields[i].name.getNameKey(), SymbolKind::Field).front();
			analyzer.requireAccess(*member.symbol, context, n->fields[i]->getSpan());
			const ResolvedType                required = analyzer.substitute(*analyzer.declarations.at(member.symbol).value, member.arguments);
			const std::optional<ResolvedType> actual   = onPath(b_continues, opt_unreachable).scalar(*n->fields[i], &required);
			if (actual) require({ *actual }, { required }, n->fields[i]->getSpan(), Code::InvalidStructField);
			b_continues &= actual.has_value();
		}
		return b_continues ? value(*hint) : ExpressionInfo::never();
	}
	if (const auto *n = dynamic_cast<const IndexExpression *>(&node)) {
		const ExpressionInfo ei_array = scalarInfo(*n->array);
		if (ei_array.types.size() != 1) {
			std::optional<BodyChecker> opt_unreachable;
			onPath(false, opt_unreachable).scalar(*n->index);
			return ExpressionInfo::never();
		}
		const ResolvedType &array = ei_array.types.front();
		if (array.declaration && !array.array()) {
			const std::vector<Candidate> v_getters = analyzer.members(array, toString(OIndexRead), SymbolKind::Operator);
			if (v_getters.empty()) fail(Code::InvalidIndex, node.getSpan(), "This type has no index getter");
			std::optional<BodyChecker> opt_unreachable;
			BodyChecker               &bc_index = onPath(ei_array.fallsThrough, opt_unreachable);
			ExpressionInfo ei_element = bc_index.invoke(v_getters.front().symbol->name, node.getSpan(), { { .expression = n->index } }, v_getters);
			ei_element.indexed        = bc_index.indexAccess(ei_element, node.getSpan());
			if (ei_element.fallsThrough) bc_index.mutatingReceiver(*n->array, array);
			if (ei_array.receiverFieldPath != ReceiverFieldPath::None) {
				ei_element.receiverFieldPath = ReceiverFieldPath::Indirect;
			}
			ei_element.fallsThrough &= ei_array.fallsThrough;
			return ei_element;
		}
		std::optional<BodyChecker>        opt_unreachable;
		const std::optional<ResolvedType> opt_index = onPath(ei_array.fallsThrough, opt_unreachable).scalar(*n->index);
		if ((opt_index && !opt_index->integer()) || !array.array()) {
			fail(Code::InvalidIndex, node.getSpan(), "Indexing requires an array and an integer index");
		}
		ExpressionInfo ei_element = value(array.element(), nullptr, ei_array.receiverFieldPath);
		if (!ei_array.arrayShapes.empty() && hasArrayShape(array.element())) ei_element.arrayShapes = { ei_array.arrayShapes.front().element() };
		ei_element.fallsThrough = ei_array.fallsThrough && opt_index.has_value();
		return ei_element;
	}
	if (const auto *n = dynamic_cast<const UnaryExpression *>(&node)) {
		const Operator o_operation = n->op.getOperator();
		if (const auto *literal = dynamic_cast<const IntegerLiteral *>(n->operand.get()); literal && o_operation == OMinus) {
			const ExpressionInfo result = value(literalInteger(*literal, hint, true, analyzer.program.layout, b_inferenceDefaults));
			if (ExpressionFacts *ef_numeric = record ? &bf_facts.expressions : ef_probeConstants) {
				ExpressionInfo &ei_literal = ef_numeric->insert_or_assign(literal, result).first->second;
				ei_literal.numericConstant = IntegerConstant{ .magnitude = literal->value };
			}
			return result;
		}
		const ExpressionInfo ei_operand = o_operation == ONot ? testOperand(*n->operand) : scalarInfo(*n->operand, hint, floats);
		if (!ei_operand.fallsThrough) return ExpressionInfo::never();
		const ResolvedType    &operand = ei_operand.types.front();
		std::vector<Candidate> group   = analyzer.members(operand, n->op.getNameKey(), SymbolKind::Operator);
		std::erase_if(group, [&] (const Candidate &candidate) {
			const auto &md_method = dynamic_cast<const MethodDeclaration &>(*callable(*candidate.symbol));
			return md_method.operatorMember->selector || md_method.operatorMember->provider || !md_method.parameters.empty();
		});
		if (!group.empty()) {
			return callOperator(group.front(), *n->operand, operand, n->op, node.getSpan());
		}
		requirePresentOperand(operand, n->operand->getSpan());
		if (o_operation == OTilde) {
			if (!operand.integer())
				fail(Code::UnaryOperand, node.getSpan(), std::format("Operator '{}' requires an integer operand", n->op.getLexeme()));
			return value(operand);
		}
		if ((o_operation == ONot && operand != ResolvedType(KBoolean)) || (o_operation != ONot && !analyzer.numeric(operand))) {
			fail(Code::UnaryOperand, node.getSpan(), "Invalid unary operand");
		}
		if (o_operation == ONot) {
			TestPaths tp_paths = splitTest(*n->operand, ei_operand);
			tp_test            = { .yes = std::move(tp_paths.no), .no = std::move(tp_paths.yes) };
			e_test             = n;
		}
		return value(operand);
	}
	if (const auto *n = dynamic_cast<const FieldAccessExpression *>(&node)) {
		return field(*n);
	}
	if (const auto *n = dynamic_cast<const CallExpression *>(&node)) {
		return call(*n, expected);
	}
	if (const auto *mc_method = dynamic_cast<const MemberCallExpression *>(&node)) {
		if (!record && !ef_probeConstants && checksNumericMethod(mc_method->name.getNameKey())) {
			// A numeric method can reject its own operands before an enclosing overload is selected.
			ExpressionFacts ef_constants;
			BodyChecker     bc_probe   = *this;
			bc_probe.ef_probeConstants = &ef_constants;
			ExpressionInfo ei_call     = bc_probe.memberCall(*mc_method, expected);
			fs_flow                    = std::move(bc_probe.fs_flow);
			return ei_call;
		}
		return memberCall(*mc_method, expected);
	}
	if (const auto *n = dynamic_cast<const ClassCreationExpression *>(&node)) {
		return create(*n);
	}
	if (const auto *n = dynamic_cast<const ClassDeletionExpression *>(&node)) {
		checkValidatorReceiver(n->receiver.get(), node.getSpan());
		const std::optional<ResolvedType> opt_receiver = scalar(*n->receiver);
		if (!opt_receiver) return ExpressionInfo::never();
		if (readOnlyDefaultRoot(*n->receiver))
			fail(Code::InvalidParameterDefault, n->getSpan(), "A default cannot delete a read-only receiver", &pd_default->name);
		const ResolvedType &rt = *opt_receiver;
		if (!analyzer.referenceType(rt.nullable() ? rt.element() : rt)) {
			fail(Code::InvalidClassLifecycle, node.getSpan(), std::format("{} requires a class instance", toString(KDelete)));
		}
		invalidateShared();
		const auto group = analyzer.members(rt.nullable() ? rt.element() : rt, std::format("{}{}", toString(OTilde), rt.name), SymbolKind::Destructor);
		return group.empty() ? ExpressionInfo{} : invoke(n->keyword, node.getSpan(), {}, group);
	}
	if (const auto *n = dynamic_cast<const CastExpression *>(&node)) {
		return cast(*n);
	}
	if (const auto *n = dynamic_cast<const TypeCheckExpression *>(&node)) {
		return typeCheck(*n);
	}
	if (const auto *ee_fallback = dynamic_cast<const ElvisExpression *>(&node)) {
		if (const std::optional<ExpressionInfo> opt_call =
		            binaryOperator({ ee_fallback->left, ee_fallback->op, ee_fallback->fallback }, hint, true, floats))
			return *opt_call;
		return elvis(*ee_fallback, expected, floats);
	}
	if (const auto *n = dynamic_cast<const GuardedReceiver *>(&node)) {
		if (!gp_payload || &gp_payload->node != n) fail(Code::INTERNAL, node.getSpan(), "Guarded payload outside its access expression");
		return gp_payload->value;
	}
	if (const auto *n = dynamic_cast<const GuardedAccessExpression *>(&node)) {
		const ExpressionInfo ei_source = scalarInfo(*n->getReceiver());
		GuardedPayload       gp_present{ .node = *n->payload, .value = ExpressionInfo::never() };
		if (ei_source.types.size() == 1) {
			ResolvedType rt_source = ei_source.types.front();
			if (!rt_source.nullable()) {
				const std::optional<TypedPlace> tp_place = locate(*n->getReceiver());
				if (tp_place && tp_place->type.nullable()) rt_source = tp_place->type;
			}
			if (!rt_source.nullable()) fail(Code::InvalidGuardedReceiver, n->op.getSpan(), "Guarded access requires a nullable receiver");
			gp_present.value                 = value(ei_source.types.front().nullable() ? rt_source.element() : ei_source.types.front());
			gp_present.value.representedType = ei_source.representedType;
		}
		const bool  b_present    = ei_source.fallsThrough && !ei_source.types.front().nullable();
		BodyChecker bc_present   = *this;
		bc_present.fs_flow.exits = {};
		bc_present.assumePresent(*n->getReceiver());
		if (!ei_source.fallsThrough) bc_present.we_capture = nullptr;
		bc_present.gp_payload = &gp_present;
		ExpressionInfo result = bc_present.expression(*n->continuation, expected, discard);
		if (result.types.size() > 1) fail(Code::MultipleResultsInScalar, n->continuation->getSpan(), "Guarded access requires at most one result");
		if (ei_source.fallsThrough) {
			mergeExits(fs_flow.exits, bc_present.fs_flow.exits);
			if (b_present)
				fs_flow.narrowed = std::move(bc_present.fs_flow.narrowed);
			else if (result.fallsThrough)
				intersect(fs_flow.narrowed, bc_present.fs_flow.narrowed);
		}
		result.fallsThrough = ei_source.fallsThrough && (!b_present || result.fallsThrough);
		result.representedType.reset();
		for (ResolvedType &rt : result.types) {
			if (!rt.nullable()) {
				rt.suffixes.emplace_back(toString(OQuestion));
			}
		}
		return result;
	}
	if (const auto *n = dynamic_cast<const FunctionBlockExpression *>(&node)) {
		if (n->declaration.returnTypes.empty())
			fail(Code::BlockReturnTypeRequired, n->declaration.name.getSpan(), "A deferred binding requires a result type");
		BodyChecker inner       = *this;
		inner.t_deferredBinding = &n->declaration.name;
		inner.returns.clear();
		for (const TypeReference &ref : n->declaration.returnTypes) {
			ResolvedType rt_type = bodyType(ref);
			if (rt_type != ResolvedType(KVoid)) inner.returns.push_back(std::move(rt_type));
		}
		inner.scopes.emplace_back();
		inner.lt_loop       = nullptr;
		inner.fs_flow.exits = {};
		std::erase_if(inner.fs_flow.narrowed, [] (const Narrowing::value_type &entry) { return entry.first.fact != PlaceFact::RepresentedType; });
		inner.forgetMutableMetadata(inner.fs_flow.narrowed);
		std::shared_ptr<WriteEffects> we_writes = std::make_shared<WriteEffects>();
		inner.we_capture                        = we_writes.get();
		inner.checkBody(n->declaration.body);
		we_deferred = std::move(we_writes);
		return { .types = inner.returns };
	}
	if (const auto *n = dynamic_cast<const ProviderAccessExpression *>(&node)) return providerAccess(*n);
	if (const auto *n = dynamic_cast<const StateCallExpression *>(&node)) {
		const Symbol                     *qualifier    = nullptr;
		const std::optional<ResolvedType> opt_receiver = stateCallReceiver(*n, qualifier);
		const Expression                 &object       = n->objectReceiver(qualifier != nullptr);
		if (!opt_receiver) {
			std::optional<BodyChecker> opt_unreachable;
			for (const CallArgument &ca_argument : n->suppliedArguments) onPath(false, opt_unreachable).scalar(*ca_argument.expression);
			return ExpressionInfo::never();
		}
		if (readOnlyDefaultRoot(object))
			fail(Code::InvalidParameterDefault, n->name.getSpan(), "A default cannot call a state method on a read-only receiver",
			     &pd_default->name);
		if (opt_receiver->nullable()) fail(Code::NullablePayloadAccess, n->name.getSpan(), "A state call requires a non-null receiver");
		const ResolvedType    &rt_host     = rt_attachment && isSelfReference(object) ? *rt_attachment : *opt_receiver;
		const bool             scalarState = analyzer.program.numberConstraintState && analyzer.numeric(rt_host);
		std::vector<Candidate> v_methods   = analyzer.members(scalarState ? analyzer.ownerType(*analyzer.program.numberInterface) : rt_host,
		                                                    n->name.getNameKey(), SymbolKind::StateMethodContract);
		if (v_methods.empty()) fail(Code::InvalidStateTarget, n->name.getSpan(), "Unknown state method '" + n->name.getLexeme() + "'");
		if (qualifier) {
			std::erase_if(v_methods, [&] (const Candidate &candidate) {
				if (!candidate.dispatch) return true;
				const auto        &dispatch = *candidate.dispatch;
				const StateMethod *method   = analyzer.dispatchFor(dispatch.receiver).stateTarget(dispatch.contract);
				return !method || !method->implementations.contains(qualifier);
			});
			if (v_methods.empty())
				fail(Code::InvalidStateDispatch, n->name.getSpan(),
				     "State '" + qualifier->name.getLexeme() + "' does not implement '" + n->name.getLexeme() + "'", &qualifier->name);
			for (auto &method : v_methods) method.dispatch->qualifier = qualifier;
		}
		if (scalarState) {
			const auto    *name    = dynamic_cast<const NameExpression *>(&object);
			const Binding *binding = name ? local(name->name.getNameKey()) : nullptr;
			if (!rt_host.dependent() && (!binding || !binding->constrained))
				fail(Code::InvalidStateDispatch, n->name.getSpan(), "This numeric binding has no active Constrained state");
			if (!rt_host.dependent())
				for (Candidate &method : v_methods) method.numericLiteralContext = rt_host;
		}
		return invoke(n->name, node.getSpan(), n->suppliedArguments, v_methods, n->typeArguments ? &*n->typeArguments : nullptr, nullptr, nullptr,
		              expected);
	}
	if (const auto *n = dynamic_cast<const StateTransitionExpression *>(&node)) {
		const std::optional<ResolvedType> opt_receiver = scalar(*n->receiver);
		if (!opt_receiver) {
			std::optional<BodyChecker> opt_unreachable;
			if (n->payload) onPath(false, opt_unreachable).scalar(*n->payload);
			return ExpressionInfo::never();
		}
		if (readOnlyDefaultRoot(*n->receiver))
			fail(Code::InvalidParameterDefault, n->getSpan(), "A default cannot change the state of a read-only receiver", &pd_default->name);
		const std::optional<Candidate> state = stateTarget(*opt_receiver, n->target, *n->receiver);
		if (!state) {
			fail(Code::InvalidStateTarget, n->target.getSpan(), "Unknown state '" + n->target.getLexeme() + "'");
		}
		if (n->leavesState()) {
			if (state->symbol == analyzer.program.numberConstraintState)
				fail(Code::InvalidStateTarget, n->target.getSpan(), "The Constrained state belongs to the numeric binding");
			invalidateShared();
			return { .types = {}, .symbol = state->symbol };
		}
		return transition(*state, n->payload, node.getSpan());
	}
	fail(Code::TypeReceiverValue, node.getSpan(), "Expected a value expression");
}
}
