// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Access.rst
// See Documentation/language/expressions/Operators.rst

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/declarations.hpp>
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
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/storage_path.hpp>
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

		const NumberLiteral *numericLiteral (const Expression &expr) {
			if (const auto *u = dynamic_cast<const UnaryExpression *>(&expr); u && isNumericPrefix(u->op.getOperator())) return numericLiteral(*u->operand);
			return dynamic_cast<const NumberLiteral *>(&expr);
		}

		bool takesNumericContext (const Expression &operand) {
			if (const auto *ue_value = dynamic_cast<const UnaryExpression *>(&operand))
				return isNumericPrefix(ue_value->op.getOperator()) && takesNumericContext(*ue_value->operand);
			if (const auto *be_value = dynamic_cast<const BinaryExpression *>(&operand)) {
				if (isShift(be_value->op.getOperator())) return takesNumericContext(*be_value->left);
				return isNumericBinary(be_value->op.getOperator()) && (takesNumericContext(*be_value->left) || takesNumericContext(*be_value->right));
			}
			return dynamic_cast<const NumberLiteral *>(&operand) || dynamic_cast<const CallSite *>(&operand) || dynamic_cast<const IfExpression *>(&operand) ||
			       dynamic_cast<const ElvisExpression *>(&operand);
		}

	}

	bool BodyChecker::suppliesFloatingContext (const ResolvedType &type) const {
		if (const auto *bound = type.widthBound()) return bound->kind == NumericWidthBound::Kind::Float;
		if (type.parameter) return type.parameter->primitiveSelf == PrimitiveFamily::Float;
		if (!type.declaration) return type.name == toString(KFloat);
		return type.declaration == analyzer.program.rangeStruct && !type.arguments().empty() && suppliesFloatingContext(type.arguments().front());
	}

	ResolvedType numericOperationType (const ResolvedType &left, const ResolvedType &right) {
		if (left == right || (!left.floating() && !right.floating())) return left;
		ResolvedType rt_result(KFloat);
		rt_result.width = std::max(left.floating() ? left.width : rt_result.width, right.floating() ? right.width : rt_result.width);
		return rt_result;
	}

	ElementEvidence elementEvidence (const Expression &operand, const ExpressionFacts *facts) {
		if (facts) {
			if (const auto it = facts->find(&operand); it != facts->end()) {
				if (it->second.resultUsesTypeDefault) return ElementEvidence::Defaulted;
				if (it->second.argumentContract || it->second.leftContext || it->second.rightContext) return ElementEvidence::Typed;
			}
		}
		if (const auto *allocation = dynamic_cast<const HeapAllocationExpression *>(&operand)) return elementEvidence(*allocation->initializer, facts);
		if (const auto *al_literal = dynamic_cast<const ArrayLiteral *>(&operand)) {
			ElementEvidence ee_best = ElementEvidence::None;
			for (const ExpressionPtr &ep_element : al_literal->elements) ee_best = std::max(ee_best, elementEvidence(*ep_element, facts));
			return ee_best;
		}
		if (dynamic_cast<const NullLiteral *>(&operand) || dynamic_cast<const StructLiteral *>(&operand)) return ElementEvidence::None;
		if (const auto *fallback = dynamic_cast<const ElvisExpression *>(&operand); fallback && dynamic_cast<const NullLiteral *>(fallback->left.get()))
			return elementEvidence(*fallback->fallback, facts);
		if (const auto *ue_unary = dynamic_cast<const UnaryExpression *>(&operand)) {
			if (isNumericPrefix(ue_unary->op.getOperator())) return elementEvidence(*ue_unary->operand, facts);
		}
		if (const auto *be_binary = dynamic_cast<const BinaryExpression *>(&operand)) {
			const Operator o_operation = be_binary->op.getOperator();
			if (isShift(o_operation)) return elementEvidence(*be_binary->left, facts);
			if (isNumericBinary(o_operation) || o_operation == ORange || o_operation == ORangeInclusive)
				return std::max(elementEvidence(*be_binary->left, facts), elementEvidence(*be_binary->right, facts));
		}
		if (const auto *ie_conditional = dynamic_cast<const IfExpression *>(&operand)) {
			const auto tail = [facts] (const std::vector<StatementPtr> &body) {
				const ExpressionStatement *es_last = body.empty() ? nullptr : dynamic_cast<const ExpressionStatement *>(body.back().get());
				return es_last ? elementEvidence(*es_last->expression, facts) : ElementEvidence::None;
			};
			ElementEvidence ee_result = ie_conditional->otherwise ? tail(ie_conditional->otherwise->statements) : ElementEvidence::None;
			for (const ConditionalBranch &cb_branch : ie_conditional->branches) ee_result = std::max(ee_result, tail(cb_branch.statements));
			return ee_result;
		}
		return numericLiteral(operand) ? ElementEvidence::Literal : ElementEvidence::Typed;
	}

	ExpressionInfo BodyChecker::expression (const Expression &node, const ResultTypes *expected, bool discard, std::optional<FloatContext> floats,
	                                        const ResolvedType *broadcast, bool allowPointer) {
		const auto *ie_branch = dynamic_cast<const IfExpression *>(&node);
		if (!ie_branch && expected && expected->size() == 1 && expected->front().reference()) {
			// A reference return (including a conditional arm) yields the checked place. Keep its ordinary expression facts for lowering.
			const ExpressionInfo place = expression(node, nullptr, false, {}, nullptr, true);
			if (!place.fallsThrough) return place;
			const AddressableStorage &storage = requireReference(place, expected->front().element(), true, node.getSpan());
			return { .types = *expected, .borrow = storage.addressBorrow(place.slotRegions()) };
		}
		for (const CapturedOperand *operand = captured; operand; operand = operand->previous)
			if (operand->node == &node) {
				if (ef_probeConstants) ef_probeConstants->insert_or_assign(&node, operand->value);
				return operand->value;
			}
		if (!floats) {
			const auto floating = [this] (const ResolvedType &type) { return suppliesFloatingContext(type); };
			floats = FloatContext{ .contextual = (expected && std::ranges::any_of(*expected, floating)) || (broadcast && floating(*broadcast)) };
		}
		ResultTypes v_scalar;
		if (broadcast && !ie_branch && !dynamic_cast<const ResultListExpression *>(&node) && !(expected && dynamic_cast<const CallSite *>(&node))) {
			v_scalar.push_back(*broadcast);
			expected = &v_scalar;
		}
		ExpressionInfo info = [&] () -> ExpressionInfo {
			if (ie_branch) return condition(*ie_branch, expected, discard, *floats, broadcast, allowPointer);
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
		if (!allowPointer && !discard && std::ranges::any_of(info.types, &ResolvedType::pointerDepth))
			fail(Code::PointerLifetime, node.getSpan(), "This expression does not accept a borrowed pointer");
		if (info.resultKind() == ResultKind::Single && info.types.front().borrowDepth() != info.borrow.regions.size())
			fail(Code::PointerLifetime, node.getSpan(), "This borrow has no checked storage lifetime");
		if (!dynamic_cast<const NameExpression *>(&node) && !dynamic_cast<const FieldAccessExpression *>(&node) &&
		    !dynamic_cast<const IndexExpression *>(&node) && !dynamic_cast<const CallExpression *>(&node) && !isDereference(node)) {
			info.storage.reset();
			if (!dynamic_cast<const GuardedReceiver *>(&node)) info.finalField = nullptr;
		}
		if (pd_default && info.storage) info.storage->writable = false;
		if (validateAfter == &node && info.fallsThrough) invalidateShared();
		if (ExpressionFacts const *ef_numeric = record ? &bf_facts.expressions : ef_probeConstants)
			checkNumeric(node, info, *ef_numeric, analyzer.program.layout, numericCheck);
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

	std::optional<ResolvedType> BodyChecker::scalar (const Expression &node, const ResolvedType *expected, const std::optional<FloatContext> &floats,
	                                                 bool allowPointer) {
		ExpressionInfo ei_value = scalarInfo(node, expected, floats, allowPointer);
		if (!ei_value.fallsThrough) return std::nullopt;
		return std::move(ei_value.types.front());
	}

	ExpressionInfo BodyChecker::scalarInfo (const Expression &node, const ResolvedType *expected, std::optional<FloatContext> floats, bool allowPointer) {
		ResultTypes types;
		if (expected) {
			types.push_back(*expected);
		}
		const ExpressionInfo result = expression(node, expected ? &types : nullptr, false, std::move(floats), nullptr, allowPointer);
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
			if (binding->constantTruth) ei_read.numericConstant = IntegerConstant{ .magnitude = { *binding->constantTruth } };
			const Token   *storageName = binding->valueRoot();
			ei_read.borrow.regions     = binding->pointerRegions;
			if (!binding->deferred && (binding->type->addressableScalar() || binding->type->pointerDepth() || binding->type->borrowableGrowableArray() ||
			                           binding->type->borrowableFixedArray() || (binding->type->suffixes.empty() && asStruct(binding->type->declaration)))) {
				ei_read.storage              = AddressableStorage{ .type         = *binding->type,
				                                                   .region       = binding->storageRegion,
				                                                   .writable     = binding->mutableBinding,
				                                                   .target       = binding->alias,
				                                                   .backingLocal = storageName };
				ei_read.storage->target.slot = binding->storageRoot();
			}
			narrowRead(ei_read, { .root = binding->storageRoot() });
			if (b_constraintCandidate && use == NameUse::Value) {
				const auto it = fs_flow.narrowed.find({ .root = storageName, .fact = PlaceFact::ConstrainedValue });
				if (it != fs_flow.narrowed.end()) ei_read.numericConstant = it->second.number;
			}
			const auto it_metadata = fs_flow.narrowed.find({ .root = storageName, .path = {}, .fact = PlaceFact::RepresentedType });
			// Flow-derived metadata is checked on the selected path after overload resolution.
			if (record && it_metadata != fs_flow.narrowed.end()) ei_read.representedType = it_metadata->second.type;
			const auto current = fs_flow.narrowed.find({ .root = storageName, .path = {}, .fact = PlaceFact::CurrentShape });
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
				fail(Code::PartialClassInstance, token.getSpan(), std::format("'{}' cannot be used as a value during field initialization", toString(KSelf)));
			}
			ExpressionInfo self = value(selfType());
			if (asStruct(self.types.front().declaration))
				self.storage = AddressableStorage{ .type = self.types.front(), .region = { .depth = scopes.size() }, .writable = true, .objectField = true };
			return self;
		}
		if (spelling == toString(KState) && owner && owner->kind == SymbolKind::State) {
			const ResolvedType rt_payload = analyzer.substitute(analyzer.declarations.at(owner).requireValueType(), m_arguments);
			if (rt_payload == ResolvedType(KVoid)) fail(Code::UnknownName, token.getSpan(), "This state has no payload to read", &owner->name);
			remember(token, owner->name);
			return value(readType({ .root = &owner->name }, rt_payload), owner);
		}
		if (hasInstance()) {
			const std::vector<Candidate> fields = analyzer.members(selfType(), spelling, SymbolKind::Field);
			if (!fields.empty()) {
				const Candidate &field = fields.front();
				analyzer.requireAccess(*field.symbol, context, token.getSpan());
				checkFieldRead(*field.symbol, token);
				remember(token, field.symbol->name);
				ExpressionInfo ei_field = value(analyzer.substitute(analyzer.declarations.at(field.symbol).requireValueType(), field.arguments), field.symbol,
				                                ReceiverFieldPath::Stored);
				fieldStorage(ei_field);
				narrowRead(ei_field, { .root = &context.name, .path = { field.symbol } });
				return ei_field;
			}
		}
		return declaredValue(token, use, analyzer.lookup(context, spelling));
	}

	ExpressionInfo BodyChecker::declaredValue (const Token &token, NameUse use, const Candidates &candidates) {
		for (const Symbol *sym : candidates) {
			if (sym->kind == SymbolKind::Constant) {
				analyzer.requireAccess(*sym, context, token.getSpan());
				if (use == NameUse::Assignment) fail(Code::ImmutableBinding, token.getSpan(), "Cannot assign to a constant", &sym->name);
				if (use == NameUse::Lexical) return {};
				return constant(*sym, token);
			}
			if (sym->kind == SymbolKind::Function) {
				if (use == NameUse::Assignment) fail(Code::ExpectedBinding, token.getSpan(), "Expected a writable binding", &sym->name);
				if (use == NameUse::Lexical) return {};
				return functionValue(token, lexicalFunction(*sym), candidates.size());
			}
			if (sym->kind == SymbolKind::Type) {
				if (use == NameUse::Lexical) unknownName(token);
				fail(Code::TypeReceiverValue, token.getSpan(), "'" + token.getLexeme() + "' is a type", &sym->name);
			}
			if (sym->kind == SymbolKind::Namespace)
				fail(Code::ExpectedBinding, token.getSpan(), "Select a declaration from namespace '" + token.getLexeme() + "' with '::'", &sym->name);
		}
		unknownName(token);
	}

	ExpressionInfo BodyChecker::constant (const Symbol &symbol, const Token &use) {
		remember(use, symbol.name);
		ExpressionInfo       result = value(analyzer.declarations.at(&symbol).requireValueType(), &symbol);
		const ConstantValue &folded = analyzer.constantValue(symbol, use);
		if (const auto *number = std::get_if<NumericConstant>(&folded)) result.numericConstant = *number;
		return result;
	}

	bool BodyChecker::isSelfReference (const Expression &node) {
		const auto *ne_name = dynamic_cast<const NameExpression *>(&node);
		return ne_name && ne_name->name.getLexeme() == toString(KSelf);
	}

	Candidate BodyChecker::lexicalFunction (const Symbol &function) const {
		const Symbol *scope = analyzer.declarations.at(&function).owner;
		return { .symbol    = &function,
		         .arguments = scope ? analyzer.argumentsOf(analyzer.substitute(analyzer.ownerType(*scope), m_arguments)) : Substitutions{} };
	}

	ExpressionInfo BodyChecker::functionValue (const Token &name, const Candidate &function, std::size_t count) {
		const Symbol &symbol = *function.symbol;
		if (count != 1)
			fail(Code::FunctionValue, name.getSpan(), "Cannot infer a function value from overloaded name '" + name.getLexeme() + "'", &symbol.name);
		if (typeParameters(symbol))
			fail(Code::FunctionValue, name.getSpan(), "Cannot infer a concrete signature for generic function '" + name.getLexeme() + "'", &symbol.name);
		analyzer.requireAccess(symbol, context, name.getSpan());
		ResolvedType type(KFn);
		ResultTypes  parameters;
		for (const auto &parameter : analyzer.declarations.at(&symbol).parameters) parameters.push_back(analyzer.substitute(parameter, function.arguments));
		if (std::ranges::any_of(parameters, &ResolvedType::borrowDepth))
			fail(Code::FunctionValue, name.getSpan(), "Call a function with pointer or reference parameters directly", &symbol.name);
		type.functionArity = parameters.size();
		const auto results = analyzer.callResults(symbol, function.arguments, 0);
		if (std::ranges::any_of(results, &ResolvedType::borrowDepth))
			fail(Code::FunctionValue, name.getSpan(), "Call a function with a borrowed result directly", &symbol.name);
		parameters.insert(parameters.end(), results.begin(), results.end());
		analyzer.applyArguments(type, std::move(parameters));
		remember(name, symbol.name);
		ExpressionInfo info = value(std::move(type), &symbol);
		if (record) info.instance = analyzer.useCallable(symbol, function.arguments, context, name.getSpan());
		return info;
	}

	bool BodyChecker::hasValueName (const Token &name) const {
		if (local(name.getNameKey()) || (hasInstance() && !analyzer.members(selfType(), name.getNameKey(), SymbolKind::Field).empty())) return true;
		return std::ranges::any_of(analyzer.lookup(context, name.getNameKey()), [] (const Symbol *symbol) { return symbol->kind == SymbolKind::Constant; });
	}

	std::optional<QualifiedScope> BodyChecker::scopeNamed (const std::vector<Token> &path) const {
		auto scope = analyzer.lookupScope(context, path);
		if (scope && (hasValueName(path.front()) || analyzer.hasTypeName(context, path.front(), true))) return {};
		return scope;
	}

	std::optional<QualifiedScope> BodyChecker::scopeReceiver (const Expression &node) const {
		return scopeNamed(scopePath(node));
	}

	std::optional<ResolvedType> BodyChecker::receiverType (const Expression &node, bool forConstruction) const {
		std::optional<ResolvedType> opt_type;
		const auto                 *tr_receiver = dynamic_cast<const TypeReceiverExpression *>(&node);
		const auto                 *indexed     = dynamic_cast<const IndexedTypeReceiverExpression *>(&node);
		if (tr_receiver || (indexed && isSelfReference(indexed->namePath()) && !hasInstance())) {
			try {
				opt_type = bodyType(tr_receiver ? tr_receiver->annotation : indexed->annotation, forConstruction);
			} catch (const cde::ClothDiagnostic &error) {
				throw IntrinsicDiagnostic(error);
			}
		} else {
			const Expression &path     = indexed ? indexed->namePath() : node;
			const auto        opt_path = typeNameCandidate(path, [&] (const Token &root, const std::vector<Token> &qualifiers) {
				const bool qualified = dynamic_cast<const FieldAccessExpression *>(&path) != nullptr;
				if (!qualifiers.empty()) {
					const auto scope = scopeNamed(qualifiers);
					return scope && scope->typeRoot(root, qualified);
				}
				return (forConstruction || !hasValueName(root)) && analyzer.hasTypeName(context, root, qualified);
			});
			if (!opt_path) return {};
			try {
				opt_type = bodyType(indexed ? indexed->annotation : *opt_path, forConstruction);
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
		const bool namedRange = ei_value.symbol && ei_value.symbol->kind == SymbolKind::Constant && analyzer.program.rangeEndpoint(ei_value.types.front());
		return Receiver{ .type         = std::move(ei_value.types.front()),
		                 .fieldPath    = ei_value.receiverFieldPath,
		                 .finalField   = namedRange ? ei_value.symbol : ei_value.finalField,
		                 .fallsThrough = ei_value.fallsThrough,
		                 .represented  = ei_value.representedType,
		                 .storage      = std::move(ei_value.storage) };
	}

	ExpressionInfo BodyChecker::field (const FieldAccessExpression &node) {
		const bool                    b_self = isSelfReference(*node.receiver);
		const std::optional<Receiver> opt_receiver =
		    b_self && rp_receiverPhase == ReceiverPhase::FieldInitializer ? Receiver{ .type = recordSelf(*node.receiver) } : receiver(*node.receiver);
		if (!opt_receiver) return ExpressionInfo::never();
		const Receiver     &r_receiver = *opt_receiver;
		const ResolvedType &rt         = r_receiver.type;
		if (r_receiver.isType) {
			const auto constants = analyzer.members(rt, node.name.getNameKey(), SymbolKind::Constant);
			if (!constants.empty()) {
				const Symbol &member = *constants.front().symbol;
				analyzer.requireAccess(member, context, node.name.getSpan());
				return constant(member, node.name);
			}
		}
		if (r_receiver.isType && analyzer.members(rt, node.name.getNameKey(), SymbolKind::EnumCase).empty()) {
			const auto functions = analyzer.members(rt, node.name.getNameKey(), SymbolKind::Function);
			if (!functions.empty()) return functionValue(node.name, functions.front(), functions.size());
		}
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
			else if (analyzer.referenceType(rt) || analyzer.program.isNumber(rt))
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
		ExpressionInfo ei_field =
		    value(analyzer.substitute(analyzer.declarations.at(member.symbol).requireValueType(), member.arguments), member.symbol, rfp_path);
		if (member.symbol->kind == SymbolKind::EnumCase)
			ei_field.numericConstant = IntegerConstant{ .magnitude = { static_cast<std::uint32_t>(member.symbol->enumCaseOrdinal) } };
		ei_field.fallsThrough = r_receiver.fallsThrough;
		fieldStorage(ei_field, &r_receiver);
		if (ei_field.constantField()) {
			const auto &range        = std::get<RangeConstant>(analyzer.program.constants.at(ei_field.finalField));
			ei_field.numericConstant = range.field(member.symbol->name.getNameKey());
		}
		if (const std::optional<TypedPlace> tp_place = locate(node)) narrowRead(ei_field, tp_place->place);
		return ei_field;
	}

	ExpressionInfo BodyChecker::typeCheck (const TypeCheckExpression &node) {
		const Token                *identifier    = node.target.getBareIdentifier();
		const bool                  b_unboundName = identifier && !analyzer.hasExplicitTypeName(context, *identifier);
		const Symbol               *definition    = qualifiedTestState(node);
		const Token                *stateName     = definition ? &node.target.getName() : b_unboundName ? identifier : nullptr;
		ExpressionPtr               valueTarget;
		std::optional<ResolvedType> opt_type;
		if (node.valueCandidate && !definition) {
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
		if (const std::optional<Candidate> opt_state = initialStateTest(node, stateName, definition)) {
			recordSelf(*node.operand);
			return value(ResolvedType(KBoolean), opt_state->symbol);
		}
		const std::optional<ResolvedType> opt_source = scalar(*node.operand);
		if (stateName && opt_source) {
			if (const std::optional<Candidate> state = stateTarget(*opt_source, *stateName, *node.operand, /*allowType=*/true, definition)) {
				return value(ResolvedType(KBoolean), state->symbol);
			}
		}
		if (opt_source && opt_source->name == toString(KNull)) {
			fail(Code::ExplicitNullableType, node.operand->getSpan(), "A type test needs a typed operand");
		}
		const ResolvedType target = opt_type ? *opt_type : bodyType(node.target);
		if (target == ResolvedType(KVoid)) fail(Code::VoidType, node.target.getSpan(), "The target of 'is' must be a value type");
		if (opt_source) {
			if (const std::optional<Candidate> opt_operator = selectContext(node.op, *opt_source, target, true))
				return callOperator(*opt_operator, *node.operand, *opt_source, node.op, node.getSpan());
		}
		ExpressionInfo ei_test = opt_source ? value(ResolvedType(KBoolean), target.declaration) : ExpressionInfo::never();
		ei_test.testedType     = target;
		const ResolvedType targetPayload = target.nullable() ? target.element() : target;
		if (opt_source && targetPayload.objectReference()) {
			const ResolvedType &source   = *opt_source;
			const ResolvedType  payload  = source.nullable() ? source.element() : source;
			ei_test.primitiveMatchesTest = (payload.integer() || payload.floating()) && analyzer.accepts(targetPayload, payload);
		}
		return ei_test;
	}

	std::optional<ResolvedType> BodyChecker::elementHint (const Expression &node, FloatContext floats, std::optional<ResolvedType> *fallback) {
		if (dynamic_cast<const IntegerLiteral *>(&node) || dynamic_cast<const StructLiteral *>(&node)) return {};
		if (dynamic_cast<const FloatingPointLiteral *>(&node)) return floats.contextual ? std::nullopt : std::optional{ ResolvedType(KFloat) };
		if (const auto *al_array = dynamic_cast<const ArrayLiteral *>(&node)) {
			bool defaulted   = false;
			auto opt_element = arrayElementHint(*al_array, floats, defaulted);
			if (opt_element) opt_element->suffixes.emplace_back(ArraySuffix{ .extent = al_array->elements.size() });
			if (defaulted && fallback) {
				if (!*fallback) *fallback = opt_element;
				return {};
			}
			return opt_element;
		}
		if (const auto *elvis = dynamic_cast<const ElvisExpression *>(&node); fallback && elvis && dynamic_cast<const NullLiteral *>(elvis->left.get()))
			return elementHint(*elvis->fallback, floats, fallback);
		if (const auto *ie_conditional = dynamic_cast<const IfExpression *>(&node)) {
			std::optional<ResolvedType> opt_common;
			const std::function         branch = [&] (const std::vector<StatementPtr> &statements, const Narrowing &facts) {
				BodyChecker bc_branch      = *this;
				bc_branch.fs_flow.narrowed = facts;
				bc_branch.scopes.emplace_back();
				for (const StatementPtr &sp_item : statements) {
					if (const auto *es_tail = dynamic_cast<const ExpressionStatement *>(sp_item.get()); &sp_item == &statements.back() && es_tail)
						mergeElementHint(opt_common, bc_branch.elementHint(*es_tail->expression, floats, fallback), es_tail->getSpan(),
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
			if (ie_conditional->otherwise) branch(ie_conditional->otherwise->statements, bc_test.fs_flow.narrowed);
			return opt_common;
		}
		std::optional<ResolvedType> opt_hint;
		if (const auto *be_range = dynamic_cast<const BinaryExpression *>(&node);
		    be_range && (be_range->op.getOperator() == ORange || be_range->op.getOperator() == ORangeInclusive)) {
			if (const std::optional<ExpressionInfo> opt_call = binaryOperator(*be_range, nullptr, true, {}))
				return opt_call->fallsThrough ? std::optional{ opt_call->types.front() } : std::nullopt;
			bool                              defaulted    = false;
			const std::optional<ResolvedType> opt_endpoint = rangeEndpointHint(*be_range, &defaulted);
			if (!opt_endpoint) return {};
			const ResolvedType rt_range = rangeType(*opt_endpoint, be_range->op.getSpan());
			if (defaulted && fallback) {
				if (!*fallback) *fallback = rt_range;
				return {};
			}
			return scalar(node, &rt_range, floats);
		}
		if (const auto *ue_op = dynamic_cast<const UnaryExpression *>(&node); ue_op && isNumericPrefix(ue_op->op.getOperator())) {
			opt_hint = elementHint(*ue_op->operand, floats, fallback);
			if (!opt_hint) return {};
		} else if (const auto *be_op = dynamic_cast<const BinaryExpression *>(&node); be_op && isNumericBinary(be_op->op.getOperator())) {
			opt_hint = elementHint(*be_op->left, floats, fallback);
			if (!opt_hint && !isShift(be_op->op.getOperator())) opt_hint = elementHint(*be_op->right, floats, fallback);
			if (!opt_hint) return {};
		}
		const ExpressionInfo result = scalarInfo(node, opt_hint ? &*opt_hint : nullptr, floats);
		if (!result.fallsThrough) return {};
		const auto &type = result.types.front();
		if (fallback && result.resultUsesTypeDefault && analyzer.numeric(type)) {
			if (!*fallback) *fallback = type;
			return {};
		}
		return type;
	}

	bool BodyChecker::hasEqualityHint (const Expression &node) {
		return isDereference(node) || dynamic_cast<const NameExpression *>(&node) || dynamic_cast<const CallSite *>(&node) ||
		       dynamic_cast<const CastExpression *>(&node) || dynamic_cast<const IndexExpression *>(&node) ||
		       dynamic_cast<const FieldAccessExpression *>(&node) || dynamic_cast<const ProviderAccessExpression *>(&node) ||
		       dynamic_cast<const ElvisExpression *>(&node) || dynamic_cast<const GuardedAccessExpression *>(&node);
	}

	std::optional<ResolvedType> BodyChecker::comparisonHint (const Expression &node, bool defaultLiterals, std::optional<ResolvedType> *fallback) const {
		for (const CapturedOperand *co_value = captured; co_value; co_value = co_value->previous)
			if (co_value->node == &node)
				return co_value->value.resultKind() == ResultKind::Single ? std::optional{ co_value->value.types.front() } : std::nullopt;
		BodyChecker bc_probe = makeProbe(nullptr);
		try {
			if (defaultLiterals) {
				bc_probe.b_inferenceDefaults = true;
				return bc_probe.scalar(node);
			}
			const std::optional<ResolvedType> opt_hint = bc_probe.elementHint(node, { .contextual = true }, fallback);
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
			BodyChecker bc_probe = makeProbe(nullptr);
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

	ExpressionInfo BodyChecker::elvis (const ElvisExpression &node, const ResolvedType *expected, FloatContext floats,
	                                   const std::optional<Candidate> &leftContext, const std::optional<Candidate> &rightContext) {
		const ResolvedType *rt_expected   = expected && !expected->name.empty() ? expected : nullptr;
		const bool          b_nullLiteral = dynamic_cast<const NullLiteral *>(node.left.get()) != nullptr;
		if (b_nullLiteral && !rt_expected) {
			const ExpressionInfo ei_fallback = scalarInfo(*node.fallback, nullptr, floats);
			if (!ei_fallback.fallsThrough || ei_fallback.types.front() == ResolvedType(KNull))
				fail(Code::ExplicitNullableType, node.getSpan(), "The fallback must supply a nullable payload type");
			ResolvedType rt_nullable = ei_fallback.types.front();
			if (!rt_nullable.nullable()) rt_nullable.suffixes.emplace_back(NullableSuffix{});
			scalar(*node.left, &rt_nullable);
			return { .types = ei_fallback.types, .representedType = record ? ei_fallback.representedType : std::nullopt };
		}
		std::optional<ResolvedType> opt_context;
		if (rt_expected) {
			opt_context = *rt_expected;
			if (!opt_context->nullable()) opt_context->suffixes.emplace_back(NullableSuffix{});
		}
		ExpressionInfo ei_result{ .types = {} };
		const auto     operand = [&] (BodyChecker &checker, const Expression &source, const ResolvedType *hint, const std::optional<Candidate> &context,
		                              std::optional<OperatorSelection> &selection) {
			if (!context) return checker.scalarInfo(source, hint, floats);
			ExpressionInfo info = checker.scalarInfo(source);
			if (!info.fallsThrough) return info;
			info      = checker.callOperator(*context, source, info.types.front(), node.op, node.getSpan());
			selection = OperatorSelection{ .symbol = info.symbol, .instance = info.instance };
			return info;
		};
		const ExpressionInfo ei_left = operand(*this, *node.left, opt_context ? &*opt_context : nullptr, leftContext, ei_result.leftContext);
		if (!ei_left.fallsThrough) {
			std::optional<BodyChecker> opt_unreachable;
			onPath(false, opt_unreachable).scalar(*node.fallback, rt_expected, floats);
			return ExpressionInfo::never();
		}
		ResolvedType                    rt      = ei_left.types.front();
		const std::optional<TypedPlace> tp_left = leftContext ? std::nullopt : locate(*node.left);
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
		const auto          *hint        = rt_expected && rt_expected->nullable() ? &rt : &rt_element;
		const ExpressionInfo ei_fallback = operand(bc_missing, *node.fallback, hint, rightContext, ei_result.rightContext);
		if (b_nullLiteral) {
			mergeExits(fs_flow.exits, bc_missing.fs_flow.exits);
			fs_flow.narrowed = std::move(bc_missing.fs_flow.narrowed);
			if (!ei_fallback.fallsThrough) return { .types = { rt_element }, .fallsThrough = false };
		} else if (ei_left.types.front().nullable()) {
			if (!leftContext) assumePresent(*node.left);
			mergeExits(fs_flow.exits, bc_missing.fs_flow.exits);
			if (ei_fallback.fallsThrough) intersect(fs_flow.narrowed, bc_missing.fs_flow.narrowed);
		}
		ei_result.types = { rt_element };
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

	// A nested operation supplies its promoted type. Keep the typed integer hint separate
	// so a floating result cannot change the width of an integer subexpression.
	std::optional<ResolvedType> BodyChecker::numericPeer (const Expression &node, std::optional<ResolvedType> &integerPeer,
	                                                      std::optional<ResolvedType> &defaultPeer) {
		std::optional<ResolvedType> opt_type;
		for (const CapturedOperand *co_operand = captured; co_operand; co_operand = co_operand->previous)
			if (co_operand->node == &node && co_operand->value.types.size() == 1) opt_type = co_operand->value.types.front();
		if (!opt_type) {
			if (const auto *be_op = dynamic_cast<const BinaryExpression *>(&node)) {
				if (!isNumericBinary(be_op->op.getOperator())) return {};
				const OperandProbe *op_cached = nullptr;
				if (operatorProbes && !captured && !b_inferenceDefaults) {
					const auto it_probe = operatorProbes->find(&node);
					if (it_probe != operatorProbes->end() && it_probe->second.before == fs_flow) op_cached = &it_probe->second;
				}
				if (op_cached) {
					if (op_cached->result.overloaded) opt_type = op_cached->result.type;
				} else if (const std::optional<ExpressionInfo> opt_overload = binaryOperator(*be_op, nullptr, true, {});
				           opt_overload && opt_overload->types.size() == 1) {
					opt_type = opt_overload->types.front();
				}
				if (!opt_type) {
					const auto left = numericPeer(*be_op->left, integerPeer, defaultPeer);
					if (isShift(be_op->op.getOperator())) return left;
					const auto right = numericPeer(*be_op->right, integerPeer, defaultPeer);
					if (left && right) return numericOperationType(*left, *right);
					return left ? left : right;
				}
			} else if (const auto *ue_op = dynamic_cast<const UnaryExpression *>(&node); ue_op && isNumericPrefix(ue_op->op.getOperator())) {
				if (analyzer.hasOperator(ue_op->op.getNameKey()) && elementEvidence(*ue_op->operand) == ElementEvidence::Typed) {
					const ExpressionInfo ei_result = scalarInfo(node);
					if (ei_result.symbol && ei_result.types.size() == 1) opt_type = ei_result.types.front();
				}
				if (!opt_type) return numericPeer(*ue_op->operand, integerPeer, defaultPeer);
			} else if (dynamic_cast<const IntegerLiteral *>(&node)) {
				// Integer literals participate in float promotion without fixing an integer width.
				return ResolvedType(KInteger);
			} else if (dynamic_cast<const CallSite *>(&node)) {
				const auto result = probeOperand(node);
				if (result.defaulted && analyzer.numeric(result.type)) {
					if (!defaultPeer) defaultPeer = result.type;
					return {};
				}
				opt_type = result.type;
			} else if (dynamic_cast<const IfExpression *>(&node)) {
				opt_type = elementHint(node, { .contextual = true }, &defaultPeer);
			} else if (const auto *fallback = dynamic_cast<const ElvisExpression *>(&node);
			           fallback && dynamic_cast<const NullLiteral *>(fallback->left.get())) {
				// A bare null supplies no width. Its fallback can still need the surrounding numeric context.
				return numericPeer(*fallback->fallback, integerPeer, defaultPeer);
			} else if (hasEqualityHint(node))
				opt_type = scalar(node);
		}
		if (!opt_type || (!opt_type->integer() && !opt_type->floating())) return {};
		if (!integerPeer && opt_type->integer()) integerPeer = *opt_type;
		return opt_type;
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

	ExpressionInfo BodyChecker::logical (const BinaryExpression &node, const std::optional<Candidate> &leftContext,
	                                     const std::optional<Candidate> &rightContext) {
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
					fail(Code::BinaryOperands, node.op.getSpan(), std::format("Operator '{}' requires {} operands", node.op.getLexeme(), toString(KBoolean)));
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
		if (o_operation == OElvis) return elvis({ node.left, node.op, node.right }, expected, floats);
		if (o_operation == OAnd || o_operation == OOr) return logical(node);
		if (isShift(o_operation)) {
			const auto                 left = scalar(*node.left, expected && expected->integer() ? expected : nullptr);
			std::optional<BodyChecker> unreachable;
			const auto                 count = onPath(left.has_value(), unreachable).scalar(*node.right);
			if (!left || !count) return ExpressionInfo::never();
			requirePresentOperand(*left, node.left->getSpan());
			requirePresentOperand(*count, node.right->getSpan());
			if (!left->integer() || !count->integer())
				fail(Code::BinaryOperands, node.op.getSpan(), std::format("Operator '{}' requires integer operands", node.op.getLexeme()));
			return value(*left);
		}
		if (o_operation == ORange || o_operation == ORangeInclusive)
			return rangeValue(node, expected ? analyzer.program.rangeEndpoint(*expected) : nullptr, Code::InvalidRangeValue);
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
		const bool compare = isComparison(o_operation);
		// A literal on the left needs the right operand's promoted type before either side runs.
		const bool literalLeft = (compare || equality) && elementEvidence(*node.left) == ElementEvidence::Literal;
		const auto rightPeer   = literalLeft && elementEvidence(*node.right) == ElementEvidence::Typed ? comparisonHint(*node.right, true) : std::nullopt;
		std::optional<ResolvedType> integerPeer, floatPeer, leftDefault, rightDefault;
		if (takesNumericContext(*node.left) || takesNumericContext(*node.right)) {
			BodyChecker bc_probe = makeProbe(ef_probeConstants);
			for (const ExpressionPtr &ep_operand : { node.left, node.right }) {
				if (rightPeer && ep_operand == node.right && hasEqualityHint(*ep_operand)) {
					if (rightPeer->integer()) integerPeer = rightPeer;
					continue;
				}
				try {
					const auto type = bc_probe.numericPeer(*ep_operand, integerPeer, ep_operand == node.left ? leftDefault : rightDefault);
					if (type && type->floating()) floatPeer = floatPeer ? numericOperationType(*floatPeer, *type) : *type;
				} catch (const cde::ClothDiagnostic &) {
					// An operand can depend on effects of its predecessor. Check it with its actual incoming flow below.
				}
			}
		}
		if (!compare && expected && expected->integer() && !integerPeer) integerPeer = *expected;
		if (floatPeer && (floats.contextual || floatPeer->parameter)) {
			floats.type = floatPeer;
		} else if (floatPeer && isNumericBinary(o_operation)) {
			// With no destination, a literal starts at float and widens with its peer before rounding.
			floats.type = numericOperationType(*floatPeer, ResolvedType(KFloat));
		} else if (floats.contextual && !floats.type && !compare && expected && expected->floating()) {
			floats.type = *expected;
		}
		const std::optional<ResolvedType> opt_numeric = integerPeer ? integerPeer : floats.type;
		std::optional<ResolvedType>       opt_hint    = opt_numeric;
		if (equality && numericLiteral(*node.left) && rightPeer && rightPeer->nullable()) opt_hint = rightPeer;
		const bool nullTest = (o_operation == OEqual || o_operation == ONotEqual) &&
		                      (dynamic_cast<const NullLiteral *>(node.left.get()) || dynamic_cast<const NullLiteral *>(node.right.get()));
		// Keep integer hints independent of floating precision when the peer mixes both families.
		const auto operand = [&] (BodyChecker &checker, const Expression &source, const std::optional<ResolvedType> &peer) {
			const auto *hint        = opt_hint ? &*opt_hint : nullptr;
			const bool  left        = &source == node.left.get();
			const auto &ownDefault  = left ? leftDefault : rightDefault;
			const auto &defaultPeer = left ? rightDefault : leftDefault;
			if (ownDefault && ownDefault->floating()) {
				if (floats.type)
					hint = &*floats.type;
				else if (compare && floatPeer)
					hint = &*floatPeer;
			}
			// A default guides sibling literals only. Keep calls free to take a width from an enclosing expression.
			if (defaultPeer && elementEvidence(source) == ElementEvidence::Literal) {
				if (defaultPeer->integer() && !integerPeer) hint = &*defaultPeer;
				if (defaultPeer->floating() && !floats.type)
					return checker.scalar(source, hint, FloatContext{ .contextual = true, .type = defaultPeer }, nullTest);
			}
			if ((compare || equality) && peer && elementEvidence(source) == ElementEvidence::Literal) {
				const auto type = peer->nullable() ? peer->element() : *peer;
				// Supply precision without forcing an integer fallback to produce a floating payload.
				if (type.floating()) return checker.scalar(source, hint, FloatContext{ .contextual = true, .type = type }, nullTest);
			}
			return checker.scalar(source, hint, floats, nullTest);
		};
		const std::optional<ResolvedType> opt_left = operand(*this, *node.left, rightPeer);
		std::optional<BodyChecker>        opt_unreachable;
		opt_hint = opt_numeric;
		if (equality && opt_left && !analyzer.numeric(*opt_left) && !analyzer.program.rangeEndpoint(*opt_left) && !dynamic_cast<const NullLiteral *>(node.right.get()))
			opt_hint = hasArrayShape(*opt_left) ? comparisonShape(opt_left->nullable() ? opt_left->element() : *opt_left) : *opt_left;
		const std::optional<ResolvedType> opt_right = operand(onPath(opt_left.has_value(), opt_unreachable), *node.right, opt_left);
		if (!opt_left || !opt_right) return ExpressionInfo::never();
		const ResolvedType &left = *opt_left, &right = *opt_right;
		if (isEquality(o_operation) || equality) return this->equality(node, left, right);
		if (o_operation == OPlus && left == ResolvedType(KString) && right == left) {
			return value(left);
		}
		if (left.nullable() || right.nullable()) fail(Code::NullablePayloadAccess, node.op.getSpan(), "This operation requires a present value");
		const bool b_integerOnly = isBitwiseMask(o_operation);
		const bool b_numeric     = b_integerOnly ? left.integer() && right.integer() : analyzer.numeric(left) && analyzer.numeric(right);
		if (!b_numeric || ((left.parameter || right.parameter) && left != right)) {
			if (!analyzer.members(left, node.op.getNameKey(), SymbolKind::Operator).empty() ||
			    !analyzer.members(right, node.op.getNameKey(), SymbolKind::Operator).empty())
				fail(Code::OperatorMatch, node.op.getSpan(), "No matching overload for operator '" + node.op.getLexeme() + "'");
			fail(Code::BinaryOperands, node.op.getSpan(),
			     std::format("Operator '{}' requires {} operands", node.op.getLexeme(), b_integerOnly ? "integer" : "numeric"));
		}
		if (o_operation == OMulMul && left.integer() && right.integer() && numericCheck != NumericCheck::Deferred) {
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

	ExpressionInfo BodyChecker::cast (const CastExpression &node) {
		if (node.target.getSpelling() == toString(KVoid)) {
			const ExpressionInfo ei_operand = expression(*node.operand, nullptr, true);
			return ei_operand.fallsThrough ? ExpressionInfo{} : ExpressionInfo::never();
		}
		// Decode a signed floating literal directly in the cast's format. A computed
		// operand, including an earlier cast, has already rounded at its own width.
		std::optional<ResolvedType> opt_target;
		if (dynamic_cast<const FloatingPointLiteral *>(numericLiteral(*node.operand))) opt_target = bodyType(node.target);
		const ExpressionInfo ei_operand = scalarInfo(*node.operand, opt_target && suppliesFloatingContext(*opt_target) ? &*opt_target : nullptr);
		if (const Token *id = node.target.getBareIdentifier(); ei_operand.fallsThrough && id && !analyzer.hasExplicitTypeName(context, *id)) {
			if (const std::optional<Candidate> state = stateTarget(ei_operand.types.front(), *id, *node.operand, /*allowType=*/true)) {
				if (readOnlyDefaultRoot(*node.operand))
					fail(Code::InvalidParameterDefault, node.getSpan(), "A default cannot change the state of a read-only receiver", &pd_default->name);
				return enterState(*state, nullptr, node.getSpan());
			}
		}
		const ResolvedType to = opt_target ? *opt_target : bodyType(node.target);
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
		const bool         tagCast = source.enumeration() && (target == source || target == ResolvedType(KInteger));
		if (!(analyzer.numeric(source) && analyzer.numeric(target)) && !tagCast && !analyzer.accepts(to, from)) {
			fail(Code::InvalidCast, node.getSpan(), "Cannot cast " + from.spelling() + " to " + to.spelling());
		}
		ExpressionInfo result{ .types = { to }, .representedType = to == ResolvedType(KTypeinfo) ? ei_operand.representedType : std::nullopt };
		if (tagCast) result.numericConstant = ei_operand.numericConstant;
		if (from == ResolvedType(KNull)) result.borrow.regions.resize(to.pointerDepth());
		return result;
	}

	ExpressionInfo BodyChecker::infer (const Expression &node, const ResultTypes *expected, bool discard, FloatContext floats) {
		const ResolvedType *hint = expected && expected->size() == 1 ? &expected->front() : nullptr;
		if (const auto *fallback = dynamic_cast<const ElvisExpression *>(&node)) {
			// The fallback branch may itself supply null. Preserve the complete destination type.
			if (const auto call = binaryOperator({ fallback->left, fallback->op, fallback->fallback }, hint, true, floats)) return *call;
			return elvis(*fallback, hint, floats);
		}
		if (const auto *heap = dynamic_cast<const HeapAllocationExpression *>(&node)) {
			if (heapDestination != heap)
				fail(Code::InvalidHeapOwnership, node.getSpan(), "Initialize a local binding, return the allocation, or pass it directly to a value parameter");
			const ExpressionInfo initializer = scalarInfo(*heap->initializer, hint, floats);
			if (!initializer.fallsThrough) return ExpressionInfo::never();
			ExpressionInfo result  = value(initializer.types.front());
			result.arrayShapes     = initializer.arrayShapes;
			result.numericConstant = initializer.numericConstant;
			result.representedType = initializer.representedType;
			return result;
		}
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
		if (const auto *literal = dynamic_cast<const CharacterLiteral *>(&node)) {
			return { .types = { ResolvedType(KCharacter) }, .numericConstant = IntegerConstant{ .magnitude = { static_cast<std::uint32_t>(literal->value) } } };
		}
		if (dynamic_cast<const StringLiteral *>(&node)) {
			return value(ResolvedType(KString));
		}
		if (dynamic_cast<const NullLiteral *>(&node)) {
			ExpressionInfo result = value(payload ? expected->front() : ResolvedType(KNull));
			result.borrow.regions.resize(result.types.front().pointerDepth());
			return result;
		}
		if (const auto *text = dynamic_cast<const ConsoleTextArgument *>(&node)) {
			const auto type = scalar(*text->operand);
			if (!type) return ExpressionInfo::never();
			checkConsoleText(text->function, *text->operand, *type);
			return value(ResolvedType(KString));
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
		if (const auto *literal = dynamic_cast<const ArrayLiteral *>(&node)) return arrayLiteral(*literal, hint, floats);
		if (const auto *literal = dynamic_cast<const StructLiteral *>(&node)) return structLiteral(*literal, hint);
		if (const auto *subscript = dynamic_cast<const IndexExpression *>(&node)) return indexExpression(*subscript);
		if (const auto *n = dynamic_cast<const UnaryExpression *>(&node)) {
			const Operator o_operation = n->op.getOperator();
			if (o_operation == OAmpersand || o_operation == OMul) {
				ExpressionInfo operand = scalarInfo(*n->operand, nullptr, {}, true);
				if (!operand.fallsThrough) return ExpressionInfo::never();
				ResolvedType type = operand.types.front();
				if (o_operation == OAmpersand) {
					if (!operand.storage || (!operand.storage->type.addressableScalar() && !operand.storage->type.pointerDepth()))
						fail(Code::InvalidStorageReference, n->operand->getSpan(), "Taking an address requires a stored scalar, class handle, or pointer");
					recordBorrow(*operand.storage, operand.storage->writable);
					type = operand.storage->type;
					type.suffixes.emplace_back(PointerSuffix{ .readOnlyTarget = !operand.storage->writable });
					return { .types = { std::move(type) }, .borrow = operand.storage->addressBorrow(operand.slotRegions()) };
				}
				if (!type.pointerDepth()) fail(Code::InvalidStorageReference, n->op.getSpan(), "Dereference requires a pointer operand");
				requirePresentOperand(type, n->operand->getSpan());
				const StorageRegion target = operand.borrow.regions.back();
				operand.borrow.regions.pop_back();
				const ResolvedType slot = type.element();
				ExpressionInfo     result{ .types   = { slot },
				                           .borrow  = { .regions = std::move(operand.borrow.regions) },
				                           .storage = AddressableStorage{
					                           .type = slot, .region = target, .writable = !type.readOnlyPointer(), .target = operand.borrow.target } };
				if (operand.borrow.target.slot)
					narrowRead(result, { .root = operand.borrow.target.slot });
				else if (const auto place = locate(node))
					narrowRead(result, place->place);
				return result;
			}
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
			std::erase_if(group, [] (const Candidate &candidate) {
				const OperatorMember &form = operatorForm(*candidate.symbol);
				return form.selector || form.provider || !callable(*candidate.symbol)->parameters.empty();
			});
			if (!group.empty()) {
				return callOperator(group.front(), *n->operand, operand, n->op, node.getSpan());
			}
			requirePresentOperand(operand, n->operand->getSpan());
			if (o_operation == OTilde) {
				if (!operand.integer()) fail(Code::UnaryOperand, node.getSpan(), std::format("Operator '{}' requires an integer operand", n->op.getLexeme()));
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
		if (const auto *mc_method = dynamic_cast<const MemberCallExpression *>(&node)) {
			return memberCall(*mc_method, expected);
		}
		if (const auto *scoped = dynamic_cast<const ScopedCallExpression *>(&node)) {
			if (const auto scope = scopeReceiver(*scoped->receiver)) {
				ExpressionInfo result = callOverloads(*scoped, callCandidates(*scoped, &*scope), expected);
				result.qualifiedName  = true;
				return result;
			}
			return stateCall(*scoped, expected);
		}
		if (const auto *n = dynamic_cast<const CallExpression *>(&node)) {
			return call(*n, expected);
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
		if (const auto *n = dynamic_cast<const GuardedReceiver *>(&node)) {
			if (!gp_payload || &gp_payload->node != n) fail(Code::INTERNAL, node.getSpan(), "Guarded payload outside its access expression");
			return gp_payload->value;
		}
		if (const auto *n = dynamic_cast<const GuardedAccessExpression *>(&node)) {
			const ProbeFacts     facts(*this);
			const ExpressionInfo ei_source = scalarInfo(*n->getReceiver());
			GuardedPayload       gp_present{ .node = *n->payload, .value = ExpressionInfo::never() };
			if (ei_source.types.size() == 1) {
				ResolvedType rt_source = ei_source.types.front();
				if (!rt_source.nullable()) {
					const std::optional<TypedPlace> tp_place = locate(*n->getReceiver());
					if (tp_place && tp_place->type.nullable()) rt_source = tp_place->type;
				}
				if (!rt_source.nullable()) fail(Code::InvalidGuardedReceiver, n->op.getSpan(), "Guarded access requires a nullable receiver");
				gp_present.value =
				    value(ei_source.types.front().nullable() ? rt_source.element() : ei_source.types.front(), nullptr, ei_source.receiverFieldPath);
				gp_present.value.representedType = ei_source.representedType;
				gp_present.value.finalField      = ei_source.finalField;
				if (!ei_source.arrayShapes.empty())
					gp_present.value.arrayShapes = { refineShape(gp_present.value.types.front(), ei_source.arrayShapes.front()) };
			}
			const bool  b_present    = ei_source.fallsThrough && !ei_source.types.front().nullable();
			BodyChecker bc_present   = *this;
			bc_present.fs_flow.exits = {};
			if (ei_source.fallsThrough)
				bc_present.assumePresent(*n->getReceiver(), /*guarded=*/true);
			else
				bc_present.we_capture = nullptr;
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
					rt.suffixes.emplace_back(NullableSuffix{});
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
			std::erase_if(inner.fs_flow.narrowed, [&] (const Narrowing::value_type &entry) {
				if (entry.first.fact == PlaceFact::RepresentedType) return false;
				// A fixed local pointer still designates the same slot when the deferred body runs.
				if ((entry.first.fact == PlaceFact::PointerTarget || entry.first.fact == PlaceFact::PointerRegion) && !entry.first.dereferences) {
					const Binding *binding = storageBinding(entry.first.root);
					if (binding && !binding->mutableBinding && !binding->unknownStorage) return false;
				}
				return true;
			});
			inner.forgetMutableMetadata(inner.fs_flow.narrowed);
			std::shared_ptr<WriteEffects> we_writes = std::make_shared<WriteEffects>();
			inner.we_capture                        = we_writes.get();
			inner.checkBody(n->declaration.body);
			we_deferred = std::move(we_writes);
			return { .types = inner.returns };
		}
		if (const auto *n = dynamic_cast<const ProviderAccessExpression *>(&node)) return providerAccess(*n);
		if (const auto *n = dynamic_cast<const StateTransitionExpression *>(&node)) return stateTransition(*n);
		fail(Code::TypeReceiverValue, node.getSpan(), "Expected a value expression");
	}
}
