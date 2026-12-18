// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/class_objects.hpp>
#include <backend/dispatch.hpp>
#include <backend/enum_payloads.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/string_value.hpp>
#include <backend/value_types.hpp>

#include <cloth/abi.h>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/enum_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace backend::detail {
	namespace {

		using Code         = cde::DiagnosticCode;
		namespace growable = growable_array;
		namespace rows     = rectangular_array;

	}

	bool FunctionLowering::isBuiltinOperation (const cloth::ExpressionInfo &info) {
		// An operand context can supply a value to a built-in operator.
		return !info.symbol && !info.argumentContract && !info.dispatch;
	}

	LLVMValueRef FunctionLowering::lowerAs (const cloth::Expression &expression, const cloth::ResolvedType &destination, LLVMValueRef evaluated) {
		const cloth::ExpressionInfo &ei_source = bf_body.expressions.at(&expression);
		if (const auto *conditional = dynamic_cast<const cloth::IfExpression *>(&expression);
		    !evaluated && conditional && ei_source.resultKind() == cloth::ResultKind::Single &&
		    mf_functions.program.isNumber(destination.nullable() ? destination.element() : destination))
			return lowerIf(*conditional, ei_source.fallsThrough, ResultView(&destination, 1));
		const LLVMValueRef ir_value = evaluated ? evaluated : lowerExpression(expression);
		if (!ei_source.fallsThrough) return nullptr;
		return convertValue(ir_value, ei_source.types.front(), destination, expression);
	}

	LLVMValueRef FunctionLowering::constrainBox (LLVMValueRef boxed, const cloth::Token *binding, const cloth::ResolvedType &primitive,
	                                             const cloth::ResolvedType &destination) {
		if (!binding || !mf_functions.program.numberConstraintState) return boxed;
		const auto *local  = findLocal(binding);
		const auto  bounds = local && !local->borrow && local->constraint ? local->constraint : bindingBounds(*binding, primitive);
		if (!bounds) return boxed;
		const auto before = LLVMGetInsertBlock(ir_builder);
		const auto merge  = LLVMIsConstant(bounds) ? nullptr : appendBlock("number.boxed");
		if (merge) {
			const auto active = appendBlock("number.constrained");
			LLVMBuildCondBr(ir_builder, LLVMBuildIsNotNull(ir_builder, bounds, ""), active, merge);
			LLVMPositionBuilderAtEnd(ir_builder, active);
		}
		const auto rangeType = RangeValue::constraintType(mf_functions.valueTypes.localType(primitive));
		const auto range     = RangeValue::unpack(ir_builder, LLVMBuildLoad2(ir_builder, rangeType, bounds, ""));
		const auto boxBound  = [&] (LLVMValueRef endpoint) { return mf_functions.objects.boxNumber(ir_builder, primitive, destination, endpoint, nullptr); };
		const auto constrained =
		    objectCall(ir_builder, mf_functions.module, ObjectOperation::NumberConstrain,
			           { boxed, mf_functions.dispatch.stateTag(*mf_functions.program.numberConstraintState), boxBound(range.start), boxBound(range.end),
			             LLVMBuildZExt(ir_builder, range.inclusive, LLVMInt8TypeInContext(LLVMGetModuleContext(mf_functions.module)), "") });
		if (!merge) return constrained;
		LLVMBasicBlockRef blocks[] = { before, LLVMGetInsertBlock(ir_builder) };
		LLVMValueRef      values[] = { boxed, constrained };
		LLVMBuildBr(ir_builder, merge);
		LLVMPositionBuilderAtEnd(ir_builder, merge);
		const auto result = LLVMBuildPhi(ir_builder, LLVMTypeOf(boxed), "");
		LLVMAddIncoming(result, values, blocks, 2);
		return result;
	}

	LLVMValueRef FunctionLowering::convertValue (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination,
	                                             const cloth::Expression &at, const cloth::ExpressionInfo *cast) {
		if (source == destination) return value;
		if (source.objectReference() && destination.objectReference()) return value;
		const auto destinationPayload = destination.nullable() ? destination.element() : destination;
		if (destinationPayload.pointer() && source.pointerDepth())
			return destination.nullable() && !source.nullable() ? nullable::pack(ir_builder, value) : value;
		if (mf_functions.program.isNumber(destinationPayload)) {
			const auto primitive = source.nullable() ? source.element() : source;
			if (primitive.integer() || primitive.floating()) {
				const LLVMValueRef present    = source.nullable() ? nullable::presence(ir_builder, value) : nullptr;
				const LLVMValueRef payload    = present ? nullable::payload(ir_builder, value) : value;
				LLVMValueRef       boxed      = mf_functions.objects.boxNumber(ir_builder, primitive, destinationPayload, payload, present);
				const auto         sourceInfo = bf_body.expressions.find(&at);
				if (sourceInfo != bf_body.expressions.end()) boxed = constrainBox(boxed, sourceInfo->second.binding, primitive, destinationPayload);
				return destination.nullable() ? nullable::pack(ir_builder, boxed, present) : boxed;
			}
		}
		if (destination.nullable() && destination.element().objectReference()) {
			if (source.objectReference()) return nullable::pack(ir_builder, value);
			if (source.nullable() && source.element().objectReference()) return value;
		}
		if (source.array() && destination.array() && (rows::supported(source) || rows::supported(destination)))
			return convertRectangular(value, source, destination);
		if (growable::supported(destination) && source.array() && source.element() == destination.element()) {
			const LLVMValueRef ir_count = LLVMConstInt(sl_scalars.type(cloth::ResolvedType(cloth::KUsize)), LLVMGetArrayLength2(LLVMTypeOf(value)), false);
			const LLVMValueRef cells    = mf_functions.valueTypes.slotType(source) == LLVMTypeOf(value) ? storeInEntrySlot(value) : localSlot(source, value);
			return growable::borrow(ir_builder, mf_functions.valueTypes.localType(destination), cells, ir_count);
		}
		if (growable::supported(source) && destination.array() && source.element() == destination.element()) {
			const LLVMTypeRef ty_fixed = mf_functions.valueTypes.localType(destination);
			if (!ty_fixed) throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a representable fixed-size array");
			const growable::Elements elements  = growable::elements(ir_builder, value);
			const std::uint64_t      u64_count = LLVMGetArrayLength2(ty_fixed);
			sl_scalars.checkArrayLength(elements.length, u64_count);
			return u64_count ? mf_functions.valueTypes.loadLocal(ir_builder, destination, elements.data) : LLVMConstNull(ty_fixed);
		}
		if (!destination.nullable()) return cast ? sl_scalars.checkedCast(value, source, destination, *cast) : sl_scalars.convert(value, source, destination);
		const cloth::ResolvedType rt_payload = destination.element();
		if (source == cloth::ResolvedType(cloth::KNull)) return LLVMConstNull(mf_functions.valueTypes.localType(destination));
		if (source == rt_payload) return nullable::pack(ir_builder, value);
		if (source.array() && rt_payload.array()) return nullable::pack(ir_builder, convertValue(value, source, rt_payload, at, cast));
		const LLVMValueRef        ir_presence = source.nullable() ? nullable::presence(ir_builder, value) : nullptr;
		const cloth::ResolvedType rt_from     = source.nullable() ? source.element() : source;
		if (ir_presence && rt_from.array() && rt_payload.array()) {
			// Only a present buffer has an extent to check or cells to capture.
			const LLVMBasicBlockRef bb_absent  = LLVMGetInsertBlock(ir_builder);
			const LLVMBasicBlockRef bb_present = appendBlock("array.present");
			const LLVMBasicBlockRef bb_end     = appendBlock("array.converted");
			LLVMBuildCondBr(ir_builder, sl_scalars.predicate(ir_presence), bb_present, bb_end);
			LLVMPositionBuilderAtEnd(ir_builder, bb_present);
			const LLVMValueRef ir_array   = convertValue(nullable::payload(ir_builder, value), rt_from, rt_payload, at, cast);
			LLVMValueRef       v_values[] = { LLVMConstNull(mf_functions.valueTypes.localType(destination)), nullable::pack(ir_builder, ir_array) };
			LLVMBasicBlockRef  v_blocks[] = { bb_absent, LLVMGetInsertBlock(ir_builder) };
			LLVMBuildBr(ir_builder, bb_end);
			LLVMPositionBuilderAtEnd(ir_builder, bb_end);
			const LLVMValueRef ir_result = LLVMBuildPhi(ir_builder, LLVMTypeOf(v_values[0]), "");
			LLVMAddIncoming(ir_result, v_values, v_blocks, 2);
			return ir_result;
		}
		if (ir_presence) {
			value = nullable::payload(ir_builder, value);
			// An absent payload must pass through a checked float-to-integer cast without raising a runtime error.
			if (rt_from.floating() && rt_payload.integer())
				value = LLVMBuildSelect(ir_builder, sl_scalars.predicate(ir_presence), value, LLVMConstNull(LLVMTypeOf(value)), "");
		}
		const LLVMValueRef ir_payload = cast ? sl_scalars.checkedCast(value, rt_from, rt_payload, *cast) : sl_scalars.convert(value, rt_from, rt_payload);
		return nullable::pack(ir_builder, ir_payload, ir_presence);
	}

	LLVMValueRef FunctionLowering::readEnumField (const cloth::Symbol &field, LLVMValueRef tag, const cloth::ResolvedType &view, const cloth::TokenSpan &use) {
		const auto &type = mf_functions.program.declarations.at(&field).value;
		if (!type)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Enum payload field has no checked value type",
			                           { { .span = use, .text = field.name.getLexeme() } });
		const auto         payload = mf_functions.enumPayloads.read(ir_builder, field, tag, use);
		const LLVMValueRef value   = payload.owned ? adoptResults(payload.value, { &*type, 1 }) : payload.value;
		return readValue({ .operand = value, .type = *type, .storage = ValueStorage::Direct }, view);
	}

	LLVMValueRef FunctionLowering::lowerExpression (const cloth::Expression &expression) {
		if (const auto *heap = dynamic_cast<const cloth::HeapAllocationExpression *>(&expression)) return lowerExpression(*heap->initializer);
		const cloth::ExpressionFacts &ef_expressions = bf_body.expressions;
		const cloth::ExpressionInfo  &ei_value       = ef_expressions.at(&expression);
		const cloth::ResolvedType    *rt_result      = ei_value.resultKind() == cloth::ResultKind::Single ? &ei_value.types.front() : nullptr;
		if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Constant && cloth::isDeclarationName(expression))
			return namedConstant(mf_functions.module, mf_functions.valueTypes.localType(*rt_result), mf_functions.program.constants.at(ei_value.symbol));
		if (const auto *ie_conditional = dynamic_cast<const cloth::IfExpression *>(&expression)) {
			return lowerIf(*ie_conditional, ei_value.fallsThrough, ei_value.types);
		}
		if (const auto *ga_access = dynamic_cast<const cloth::GuardedAccessExpression *>(&expression)) return lowerGuardedAccess(*ga_access, rt_result);
		if (const auto *gr_payload = dynamic_cast<const cloth::GuardedReceiver *>(&expression)) return m_guardedPayloads.at(gr_payload);
		if (const auto *ee_fallback = dynamic_cast<const cloth::ElvisExpression *>(&expression)) {
			if (!isBuiltinOperation(ei_value)) return lowerSelectedBinary({ ee_fallback->left, ee_fallback->op, ee_fallback->fallback }, ei_value, nullptr);
			if (!ef_expressions.at(ee_fallback->left.get()).fallsThrough) return lowerExpression(*ee_fallback->left);
			if (rt_result && mf_functions.valueTypes.localType(*rt_result)) return lowerNullableFallback(*ee_fallback, *rt_result);
			if (!ei_value.fallsThrough && dynamic_cast<const cloth::NullLiteral *>(ee_fallback->left.get())) return lowerExpression(*ee_fallback->fallback);
		}
		if (const auto *rl_list = dynamic_cast<const cloth::ResultListExpression *>(&expression)) {
			std::vector<LLVMValueRef> v_values;
			v_values.reserve(rl_list->values.size());
			for (const cloth::ExpressionPtr &ep_value : rl_list->values) {
				const LLVMValueRef           ir_value = lowerExpression(*ep_value);
				const cloth::ExpressionInfo &ei_item  = ef_expressions.at(ep_value.get());
				if (!ei_item.fallsThrough) return nullptr;
				v_values.push_back(snapshot(ei_item.types.front(), ir_value));
			}
			return packResults(ir_builder, v_values);
		}
		if (const auto *sl_literal = dynamic_cast<const cloth::StructLiteral *>(&expression)) return lowerStructLiteral(*sl_literal, ei_value);
		if (const auto *al_literal = dynamic_cast<const cloth::ArrayLiteral *>(&expression)) return lowerArrayLiteral(*al_literal, ei_value);
		if (const auto *index = dynamic_cast<const cloth::IndexExpression *>(&expression)) {
			if (ei_value.indexed) return lowerIndexed(*index, *ei_value.indexed, ei_value);
			if (isBuiltinOperation(ei_value)) return lowerIndex(*index, ei_value);
		}
		if (const auto *fa_read = dynamic_cast<const cloth::FieldAccessExpression *>(&expression)) {
			if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Function)
				return mf_functions.declareFunction(*ei_value.symbol, ei_value.instance);
			if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::EnumCase)
				return LLVMConstInt(sl_scalars.type(*rt_result), ei_value.symbol->enumCaseOrdinal, false);
			if (ei_value.symbol && std::holds_alternative<const cloth::EnumFieldDeclaration *>(ei_value.symbol->declaration)) {
				const LLVMValueRef ir_tag = lowerExpression(*fa_read->receiver);
				if (!ir_tag) return nullptr;
				return readEnumField(*ei_value.symbol, ir_tag, *rt_result, fa_read->getSpan());
			}
			const auto field = lowerField(*fa_read);
			return field ? readValue(field->value, *rt_result) : nullptr;
		}
		if (dynamic_cast<const cloth::NullLiteral *>(&expression) && rt_result) {
			if (const LLVMTypeRef ty_null = mf_functions.valueTypes.localType(*rt_result)) return LLVMConstNull(ty_null);
		}
		if (dynamic_cast<const cloth::NumberLiteral *>(&expression) || dynamic_cast<const cloth::BooleanLiteral *>(&expression)) {
			return scalarConstant(sl_scalars.type(*rt_result), ei_value.numericConstant);
		}
		if (const auto *text = dynamic_cast<const cloth::ConsoleTextArgument *>(&expression)) {
			const LLVMValueRef value = lowerExpression(*text->operand);
			if (!ei_value.fallsThrough) return nullptr;
			const auto &format = bf_body.textConversions.at(text->operand.get());
			return formatValue(format.receiver, value, format, *text->operand, "");
		}
		if (const auto *text = dynamic_cast<const cloth::InterpolatedString *>(&expression)) {
			std::vector<LLVMValueRef> parts;
			for (const auto &part : text->parts) {
				const auto         format = bf_body.textConversions.find(part.get());
				const LLVMValueRef value  = format != bf_body.textConversions.end() ? formatExpression(*part, format->second) : lowerExpression(*part);
				if (!value) return nullptr;
				parts.push_back(snapshot(cloth::ResolvedType(cloth::KString), value));
			}
			const LLVMValueRef result = bl_builtins.join(parts);
			return parts.size() > 1 ? adoptText(result) : result;
		}
		if (const auto *cl_literal = dynamic_cast<const cloth::CharacterLiteral *>(&expression)) {
			return LLVMConstInt(sl_scalars.type(*rt_result), cl_literal->value, false);
		}
		if (const auto *sl_literal = dynamic_cast<const cloth::StringLiteral *>(&expression)) return string_value::literal(mf_functions.module, *sl_literal);
		if (dynamic_cast<const cloth::NameExpression *>(&expression)) {
			if (const auto it_deferred = bf_body.deferredBindings.find(ei_value.binding); it_deferred != bf_body.deferredBindings.end())
				return lowerDeferred(it_deferred->second, rt_result);
			if (const LoweredValue *lv_local = namedLocal(expression)) return readValue(*lv_local, *rt_result);
			if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Function)
				return mf_functions.declareFunction(*ei_value.symbol, ei_value.instance);
			if (ir_self && bf_body.isDirectReceiver(expression)) return ir_self;
			if (ir_self && ei_value.symbol && std::holds_alternative<const cloth::EnumFieldDeclaration *>(ei_value.symbol->declaration))
				return readEnumField(*ei_value.symbol, ir_self, *rt_result, expression.getSpan());
			if (ir_self && isStoredField(ei_value.symbol)) return readValue(selfField(*ei_value.symbol), *rt_result);
		}
		const bool stateSymbol = ei_value.symbol &&
		                         (ei_value.symbol->kind == cloth::SymbolKind::State || ei_value.symbol->kind == cloth::SymbolKind::StateAttachment);
		if (!stateSymbol && !ei_value.fallsThrough) {
			if (const auto *transition = dynamic_cast<const cloth::StateTransitionExpression *>(&expression)) return lowerExpression(*transition->receiver);
		}
		if (stateSymbol) {
			if (dynamic_cast<const cloth::NameExpression *>(&expression)) {
				const auto &selection = stateSelection(*ei_value.symbol, rt_self);
				return readValue({ .operand = ir_statePayload, .type = selection.payload, .storage = ValueStorage::Direct }, *rt_result);
			}
			if (const auto *test = dynamic_cast<const cloth::TypeCheckExpression *>(&expression)) {
				const LLVMValueRef self = lowerExpression(*test->operand);
				if (!self) return nullptr;
				const auto &source = ef_expressions.at(test->operand.get()).types.front();
				if (ei_value.symbol == mf_functions.program.numberConstraintState && (source.integer() || source.floating())) {
					const auto *binding = ef_expressions.at(test->operand.get()).binding;
					if (const auto *slot = findLocal(binding); slot && !slot->borrow && slot->constraint)
						return LLVMBuildZExt(ir_builder, LLVMBuildIsNotNull(ir_builder, slot->constraint, ""),
						                     LLVMInt8TypeInContext(LLVMGetModuleContext(mf_functions.module)), "");
					return bl_builtins.number(8, bf_body.bindingConstraints.contains(binding));
				}
				return objectCall(ir_builder, mf_functions.module, ObjectOperation::HasState,
				                  { handleOrZero(self, source), mf_functions.dispatch.stateTag(*ei_value.symbol),
				                    bl_builtins.number(8, bf_body.isDirectReceiver(*test->operand)) });
			}
			const auto *transition = dynamic_cast<const cloth::StateTransitionExpression *>(&expression);
			if (const auto *cast = dynamic_cast<const cloth::CastExpression *>(&expression); transition || cast) {
				const auto &source = transition ? *transition->receiver : *cast->operand;
				if (const LLVMValueRef self = lowerExpression(source)) {
					if (transition && transition->leavesState())
						return objectCall(ir_builder, mf_functions.module, ObjectOperation::Leave, { self, mf_functions.dispatch.stateTag(*ei_value.symbol) });
					enterState(self, stateSelection(*ei_value.symbol, bf_body.isDirectReceiver(source) ? rt_self : ef_expressions.at(&source).types.front()),
					           transition ? transition->payload.get() : nullptr);
				}
				return nullptr;
			}
		}
		if (const auto *deletion = dynamic_cast<const cloth::ClassDeletionExpression *>(&expression)) {
			const LLVMValueRef receiver = lowerExpression(*deletion->receiver);
			if (!receiver) return nullptr;
			const LLVMValueRef handle = handleOrZero(receiver, ef_expressions.at(deletion->receiver.get()).types.front());
			return objectCall(ir_builder, mf_functions.module, ObjectOperation::Delete, { handle, LLVMConstNull(LLVMTypeOf(handle)) });
		}
		if (const auto *creation = dynamic_cast<const cloth::ClassCreationExpression *>(&expression)) return lowerConstruction(*creation, ei_value);
		if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Operator) {
			if (const auto *unary = dynamic_cast<const cloth::UnaryExpression *>(&expression)) return lowerUnaryOperator(*unary->operand, ei_value);
			if (const auto *cast = dynamic_cast<const cloth::CastExpression *>(&expression)) return lowerUnaryOperator(*cast->operand, ei_value);
			if (const auto *test = dynamic_cast<const cloth::TypeCheckExpression *>(&expression)) return lowerUnaryOperator(*test->operand, ei_value);
		}
		if (const auto *call = dynamic_cast<const cloth::ScopedCallExpression *>(&expression); call && !ei_value.qualifiedName)
			return lowerObjectCall(*call, ei_value, &call->objectReceiver(ei_value.dispatch && ei_value.dispatch->qualifier));
		if (const auto *mc_call = dynamic_cast<const cloth::MemberCallExpression *>(&expression);
		    mc_call && !(ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Function)) {
			if (!ef_expressions.at(mc_call->receiver.get()).fallsThrough) return lowerExpression(*mc_call->receiver);
			if (ei_value.arrayMutation) return lowerArrayMutation(*mc_call, *ei_value.arrayMutation);
			if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Method) return lowerObjectCall(*mc_call, ei_value, mc_call->receiver.get());
		} else if (const auto *ce_call = dynamic_cast<const cloth::CallExpression *>(&expression)) {
			if (!ei_value.storage) return lowerCall(*ce_call);
			const auto slot = indirectSlot(expression);
			return slot ? readValue(*slot, *rt_result) : nullptr;
		}
		if (const auto *ce_cast = dynamic_cast<const cloth::CastExpression *>(&expression); ce_cast && isBuiltinOperation(ei_value)) {
			if (!ei_value.fallsThrough || ei_value.resultKind() == cloth::ResultKind::Empty) {
				lowerExpression(*ce_cast->operand);
				return nullptr;
			}
			const cloth::ResultTypes &v_source = ef_expressions.at(ce_cast->operand.get()).types;
			if (rt_result && mf_functions.valueTypes.localType(*rt_result) && v_source.size() == 1 && mf_functions.valueTypes.localType(v_source.front())) {
				if (mf_functions.program.isNumber(rt_result->nullable() ? rt_result->element() : *rt_result) &&
				    (v_source.front().integer() || v_source.front().floating()))
					return lowerAs(*ce_cast->operand, *rt_result);
				const LLVMValueRef value = lowerExpression(*ce_cast->operand);
				if (ei_value.receiverChecks.atAccess) validateReference(value, v_source.front(), bf_body.isDirectReceiver(*ce_cast->operand));
				return convertValue(value, v_source.front(), *rt_result, *ce_cast->operand, &ei_value);
			}
		}
		if (const auto *pa_provider = dynamic_cast<const cloth::ProviderAccessExpression *>(&expression)) {
			if (ei_value.qualifiedName && ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Function)
				return mf_functions.declareFunction(*ei_value.symbol, ei_value.instance);
			if (!ei_value.fallsThrough && isBuiltinOperation(ei_value)) return lowerExpression(*pa_provider->receiver);
			if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Operator) return lowerUnaryOperator(*pa_provider->receiver, ei_value);
			if (const auto *provider = bf_body.providerFor(*pa_provider)) return lowerProvider(*pa_provider, ei_value, *provider);
		}
		if (const auto *tc_test = dynamic_cast<const cloth::TypeCheckExpression *>(&expression)) {
			if (const auto it_test = bf_body.valueTests.find(tc_test); it_test != bf_body.valueTests.end()) return lowerBinary(*it_test->second);
			if (!ei_value.fallsThrough) return lowerExpression(*tc_test->operand);
			if (ei_value.testedType && !ei_value.argumentContract) {
				const LLVMValueRef operand = lowerExpression(*tc_test->operand);
				if (!operand) return nullptr;
				const auto &target        = *ei_value.testedType;
				const auto  targetPayload = target.nullable() ? target.element() : target;
				const auto &source        = ef_expressions.at(tc_test->operand.get()).types.front();
				const auto  sourcePayload = source.nullable() ? source.element() : source;
				const bool   directSelf    = bf_body.isDirectReceiver(*tc_test->operand);
				LLVMValueRef match;
				if (mf_functions.program.isNumber(sourcePayload))
					match = numberIs({ .handle = handleOrZero(operand, source), .directSelf = directSelf }, targetPayload);
				else if (sourcePayload.objectReference() && targetPayload.objectReference())
					match = objectCall(ir_builder, mf_functions.module, ObjectOperation::Is,
					                   { handleOrZero(operand, source), mf_functions.objects.typeTag(targetPayload), bl_builtins.number(8, directSelf) });
				else
					match = bl_builtins.number(8, sourcePayload == targetPayload || ei_value.primitiveMatchesTest);
				if (!source.nullable()) return match;
				return LLVMBuildSelect(ir_builder, sl_scalars.predicate(nullable::presence(ir_builder, operand)), match,
				                       bl_builtins.number(8, target.nullable()), "");
			}
		}
		if (const auto *ue_unary = dynamic_cast<const cloth::UnaryExpression *>(&expression); ue_unary && isBuiltinOperation(ei_value)) {
			if (!ei_value.fallsThrough) return lowerExpression(*ue_unary->operand);
			if (ue_unary->op.getOperator() == cloth::OAmpersand) return storageAddress(*ue_unary->operand);
			if (ue_unary->op.getOperator() == cloth::OMul) {
				const auto slot = indirectSlot(expression);
				return slot ? readValue(*slot, *rt_result) : nullptr;
			}
			if (rt_result && sl_scalars.type(*rt_result)) {
				const LLVMValueRef ir_operand = lowerExpression(*ue_unary->operand);
				switch (ue_unary->op.getOperator()) {
					case cloth::OPlus:
						return ir_operand;
					case cloth::OMinus:
						return rt_result->floating() ? LLVMBuildFNeg(ir_builder, ir_operand, "") : LLVMBuildNeg(ir_builder, ir_operand, "");
					case cloth::OTilde:
						return LLVMBuildNot(ir_builder, ir_operand, "");
					case cloth::ONot:
						return sl_scalars.boolean(LLVMBuildNot(ir_builder, sl_scalars.predicate(ir_operand), ""));
					default:
						break;
				}
			}
		}
		if (const auto *be_binary = dynamic_cast<const cloth::BinaryExpression *>(&expression)) {
			return lowerBinary(*be_binary);
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering does not support this expression",
		                           { { .span = expression.getSpan(), .text = "unsupported expression" } });
	}

	LLVMValueRef FunctionLowering::lowerUntilExit (const std::vector<cloth::ExpressionPtr> &elements) {
		for (const cloth::ExpressionPtr &ep_element : elements) {
			lowerExpression(*ep_element);
			if (!bf_body.expressions.at(ep_element.get()).fallsThrough) break;
		}
		return nullptr;
	}

	LLVMValueRef FunctionLowering::lowerStructLiteral (const cloth::StructLiteral &literal, const cloth::ExpressionInfo &info) {
		const cloth::CheckedProgram &cp_program = mf_functions.program;
		if (!info.fallsThrough) return lowerUntilExit(literal.fields);
		const cloth::ResolvedType &rt_struct = info.types.front();
		const LLVMTypeRef          ty_struct = mf_functions.valueTypes.localType(rt_struct);
		if (!ty_struct) {
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported storage type for every struct field",
			                           { { .span = literal.getSpan(), .text = "unsupported struct literal" } });
		}
		const cloth::StructLayout &sl_layout = cp_program.structLayouts.at(rt_struct);
		LLVMValueRef               ir_struct = LLVMConstNull(ty_struct);
		for (std::size_t st_index = 0; st_index < literal.fields.size(); ++st_index) {
			const auto        &field    = sl_layout.fields.at(st_index).type;
			const LLVMValueRef ir_field = snapshot(field, lowerAs(*literal.fields[st_index], field));
			ir_struct = mf_functions.valueTypes.insertStructField(ir_builder, rt_struct, ir_struct, static_cast<unsigned>(st_index), ir_field);
		}
		if (const auto *endpoint = cp_program.rangeEndpoint(rt_struct); endpoint && endpoint->floating())
			RangeValue::unpackChecked(ir_builder, ir_struct, sl_scalars, *endpoint);
		return ir_struct;
	}

	const cloth::ResolvedType &FunctionLowering::contextOperandType (const cloth::Expression                       &source,
	                                                                 const std::optional<cloth::OperatorSelection> &context) const {
		return context ? mf_functions.signature(*context->symbol, context->instance).returns.front() : bf_body.expressions.at(&source).types.front();
	}

	LLVMValueRef FunctionLowering::lowerContextOperand (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context,
	                                                    LLVMValueRef evaluated, bool check) {
		if (context) return lowerUnaryOperator(source, *context, evaluated, check);
		return evaluated ? evaluated : lowerExpression(source);
	}

	LLVMValueRef FunctionLowering::lowerContextAs (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context, bool check,
	                                               const cloth::ResolvedType &destination) {
		if (!context) return lowerAs(source, destination);
		const auto value = lowerUnaryOperator(source, *context, nullptr, check);
		return value ? convertValue(value, contextOperandType(source, context), destination, source) : nullptr;
	}

	LLVMValueRef FunctionLowering::rangeContains (const RangeValue &range, LLVMValueRef value, const cloth::ResolvedType &type) const {
		const LLVMValueRef ir_lower = sl_scalars.compare(cloth::OLessEqual, range.start, value, type);
		const LLVMValueRef ir_upper = sl_scalars.withinRangeEnd(value, range.end, range.inclusive, type);
		return LLVMBuildAnd(ir_builder, ir_lower, ir_upper, "");
	}

	LLVMValueRef FunctionLowering::lowerRangeComparison (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
		const auto &leftType = contextOperandType(*binary.left, info.leftContext), &rightType = contextOperandType(*binary.right, info.rightContext);
		const auto *leftEndpoint = mf_functions.program.rangeEndpoint(leftType);
		// In value : range, the value already has the endpoint type.
		const auto &endpoint = leftEndpoint ? *leftEndpoint : leftType;
		const auto  result   = [&] (LLVMValueRef predicate) {
			return sl_scalars.boolean(binary.op.getOperator() == cloth::ONotEqual ? LLVMBuildNot(ir_builder, predicate, "") : predicate);
		};
		const auto leftValue  = [&] { return lowerContextOperand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments); };
		const auto rightValue = [&] { return lowerContextOperand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess); };
		if (leftType.nullable() || rightType.nullable()) {
			const auto &nullableType = leftType.nullable() ? leftType : rightType;
			const auto  lhs          = convertValue(leftValue(), leftType, nullableType, *binary.left);
			const auto  rhs          = convertValue(rightValue(), rightType, nullableType, *binary.right);
			return result(RangeValue::equalPacked(ir_builder, lhs, rhs, sl_scalars, endpoint, true));
		}

		const auto rightRange = [&] { return lowerRange(*binary.right, endpoint, info.rightContext ? rightValue() : nullptr); };
		if (leftEndpoint) {
			const auto lhs = lowerRange(*binary.left, endpoint, info.leftContext ? leftValue() : left);
			if (info.range == cloth::RangeOperation::Equal) return result(lhs.equal(ir_builder, rightRange(), sl_scalars, endpoint));
			return result(rangeContains(lhs, rightValue(), endpoint));
		}
		const auto member = leftValue();
		return result(rangeContains(rightRange(), member, endpoint));
	}

	LLVMValueRef FunctionLowering::lowerBinary (const cloth::BinaryExpression &binary, LLVMValueRef left) {
		const cloth::ExpressionFacts &ef_facts  = bf_body.expressions;
		const cloth::ExpressionInfo  &ei_binary = ef_facts.at(&binary);
		const cloth::Operator         o_op      = binary.op.getOperator();
		if (ei_binary.shortCircuit) return lowerLogical(binary, ei_binary, left);
		if (ei_binary.range == cloth::RangeOperation::Equal || ei_binary.range == cloth::RangeOperation::Membership)
			return lowerRangeComparison(binary, ei_binary, left);
		if (ei_binary.fallsThrough && isBuiltinOperation(ei_binary)) {
			if (cloth::isEquality(o_op) && !ei_binary.range) return lowerBuiltinEquality(binary, ei_binary, left);
			if (ei_binary.range == cloth::RangeOperation::Construct) {
				const auto &type = ei_binary.types.front();
				if (const auto *endpoint = mf_functions.program.rangeEndpoint(type))
					return lowerRangeBounds(binary, *endpoint).pack(ir_builder, mf_functions.valueTypes.localType(type));
			}
			if (o_op == cloth::OPlus && ei_binary.types.front() == cloth::ResolvedType(cloth::KString)) {
				const auto        &checks  = ei_binary.receiverChecks;
				const auto         lhs     = lowerContextOperand(*binary.left, ei_binary.leftContext, left, checks.beforeArguments);
				const LLVMValueRef parts[] = { snapshot(ei_binary.types.front(), lhs),
				                               lowerContextOperand(*binary.right, ei_binary.rightContext, nullptr, checks.atAccess) };
				return adoptText(bl_builtins.join(parts));
			}
		}
		if (ei_binary.leftContext || ei_binary.rightContext || (ei_binary.symbol && ei_binary.symbol->kind == cloth::SymbolKind::Operator))
			return lowerSelectedBinary(binary, ei_binary, left);
		if (isBuiltinOperation(ei_binary) && !ei_binary.range) {
			const cloth::ExpressionInfo &ei_left = ef_facts.at(binary.left.get());
			if (!ei_binary.fallsThrough) {
				// The checker can record an exit before it selects an operand type for the operation.
				if (!left) lowerExpression(*binary.left);
				if (ei_left.fallsThrough) lowerExpression(*binary.right);
				return nullptr;
			}
			const cloth::ExpressionInfo &ei_right = ef_facts.at(binary.right.get());
			if ((!cloth::isComparison(o_op) || ei_binary.comparisonType) && ei_binary.resultKind() == cloth::ResultKind::Single &&
			    ei_left.resultKind() == cloth::ResultKind::Single && ei_right.resultKind() == cloth::ResultKind::Single &&
			    sl_scalars.type(ei_left.types.front()) && sl_scalars.type(ei_right.types.front())) {
				const cloth::ResolvedType &rt_operand = ei_binary.comparisonType ? *ei_binary.comparisonType : ei_binary.types.front();
				const LLVMValueRef         ir_left    = lowerAs(*binary.left, rt_operand, left);
				if (cloth::isShift(o_op))
					return sl_scalars.shift(o_op, ir_left, lowerExpression(*binary.right), rt_operand, ei_right.types.front().unsignedInteger());
				const LLVMValueRef ir_right = lowerAs(*binary.right, rt_operand);
				return sl_scalars.binary(o_op, ir_left, ir_right, rt_operand);
			}
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering,
		                           std::format("LLVM lowering does not support binary operator '{}' for these operands", binary.op.getLexeme()),
		                           { { .span = binary.getSpan(), .text = "unsupported binary expression" } });
	}

	LLVMValueRef FunctionLowering::lowerBuiltinEquality (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
		const auto &leftType = contextOperandType(*binary.left, info.leftContext), &rightType = contextOperandType(*binary.right, info.rightContext);
		const auto  op          = binary.op.getOperator();
		const auto  equalResult = [&] (LLVMValueRef same) { return sl_scalars.boolean(op == cloth::ONotEqual ? LLVMBuildNot(ir_builder, same, "") : same); };
		if (const LLVMValueRef same = tryLowerArrayEquality(binary, left, leftType, rightType)) return equalResult(same);

		// Evaluate each context on its written side. A context result does not inherit self's access during destruction.
		LLVMValueRef              lhs = lowerContextOperand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments);
		const cloth::ResolvedType null(cloth::KNull), string(cloth::KString);
		const auto leftPayload = leftType.nullable() ? leftType.element() : leftType, rightPayload = rightType.nullable() ? rightType.element() : rightType;
		if (info.structEquality || (leftPayload == string && rightPayload == string)) lhs = snapshot(leftType, lhs);
		const LLVMValueRef rhs = lowerContextOperand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess);
		if (info.structEquality)
			return sl_scalars.boolean(compareValues({ .value = lhs, .type = leftType }, { .value = rhs, .type = rightType }, op, &*info.structEquality,
			                                        op == cloth::ONotEqual, binary));
		const bool directLeft  = !info.leftContext && bf_body.isDirectReceiver(*binary.left),
		           directRight = !info.rightContext && bf_body.isDirectReceiver(*binary.right);
		if (info.callsClassEquality)
			return sl_scalars.boolean(
			    compareValues({ .value = lhs, .type = leftType }, { .value = rhs, .type = rightType }, op, nullptr, false, binary, directLeft, directRight));

		if (leftType == null || rightType == null) {
			const auto        &peerType = leftType == null ? rightType : leftType;
			const LLVMValueRef peer     = leftType == null ? rhs : lhs;
			if (peerType.nullable()) return equalResult(LLVMBuildIsNull(ir_builder, nullable::presence(ir_builder, peer), ""));
			return equalResult(LLVMConstInt(LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module)), peerType == null, false));
		}
		if (leftPayload == string && rightPayload == string) {
			const auto        &type = rightType.nullable() ? rightType : leftType;
			const LLVMValueRef a = convertValue(lhs, leftType, type, *binary.left), b = convertValue(rhs, rightType, type, *binary.right);
			return equalResult(bl_builtins.equalText(a, b, type.nullable()));
		}
		if (mf_functions.program.isNumber(leftPayload) || mf_functions.program.isNumber(rightPayload)) {
			const auto &number = mf_functions.program.isNumber(leftPayload) ? leftPayload : rightPayload;
			const auto  handle = [&] (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::Expression &at) {
				auto destination = number;
				if (source.nullable()) destination.suffixes.emplace_back(cloth::NullableSuffix{});
				return handleOrZero(convertValue(value, source, destination, at), destination);
			};
			const ObjectAccess rightAccess{ .handle = handle(rhs, rightType, *binary.right), .directSelf = directRight };
			const ObjectAccess leftAccess{ .handle = handle(lhs, leftType, *binary.left), .directSelf = directLeft };
			return equalResult(equalNumbers(leftAccess, rightAccess));
		}
		if (leftPayload.objectReference() && rightPayload.objectReference()) {
			const bool optional = leftType.nullable() || rightType.nullable();
			const bool check    = (op != cloth::OIdentity || info.checkedIdentity) && (info.receiverChecks.atAccess || optional);
			const ObjectAccess rightAccess{ .handle = handleOrZero(rhs, rightType), .directSelf = directRight };
			const ObjectAccess leftAccess{ .handle = handleOrZero(lhs, leftType), .directSelf = directLeft };
			return equalResult(equalObjects(leftAccess, rightAccess, optional, check));
		}
		if (info.booleanEquality || info.comparisonType) {
			const cloth::ResolvedType type = info.comparisonType.value_or(cloth::ResolvedType(cloth::KBoolean));
			if (sl_scalars.type(type.nullable() ? type.element() : type)) {
				const LLVMValueRef a = convertValue(lhs, leftType, type, *binary.left), b = convertValue(rhs, rightType, type, *binary.right);
				return sl_scalars.binary(op, a, b, type);
			}
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering,
		                           std::format("LLVM lowering does not support binary operator '{}' for these operands", binary.op.getLexeme()),
		                           { { .span = binary.getSpan(), .text = "unsupported binary expression" } });
	}

	LLVMValueRef FunctionLowering::lowerUnaryOperator (const cloth::Expression &source, const cloth::OperatorSelection &selection, LLVMValueRef evaluated,
	                                                   bool check) {
		const LLVMValueRef self = memberReceiver(source, evaluated);
		if (!self) return nullptr;
		const auto &type = bf_body.expressions.at(&source).types.front();
		if (!type.classReference() && !valueReceiver(type))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "This operator requires a native value receiver",
			                           { { .span = source.getSpan(), .text = "unsupported operator receiver" } });
		checkMemberReceiver(self, type, bf_body.isDirectReceiver(source), check);
		return callMember(*selection.symbol, selection.instance, self, {});
	}

	LLVMValueRef FunctionLowering::lowerUnaryOperator (const cloth::Expression &operand, const cloth::ExpressionInfo &info) {
		if (info.dispatch && info.dispatch->kind != cloth::DispatchKind::Direct)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "This operator requires a native value receiver",
			                           { { .span = operand.getSpan(), .text = "unsupported operator receiver" } });
		return lowerUnaryOperator(operand, { .symbol = info.symbol, .instance = info.instance }, nullptr, info.receiverChecks.atAccess);
	}

	LLVMValueRef FunctionLowering::lowerSelectedBinary (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
		const auto unsupported = [&] {
			return cde::ClothDiagnostic(Code::UnsupportedLowering, "This operator selection has no native implementation",
			                            { { .span = binary.getSpan(), .text = "unsupported binary expression" } });
		};
		if (info.liftedEquality) {
			LLVMValueRef structReceiver = nullptr;
			const auto evaluate = [&] (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context, LLVMValueRef value, bool check,
			                           bool receiver) -> OperatorOperand {
				if (context)
					return { .value = lowerUnaryOperator(source, *context, value, check),
					         .type  = mf_functions.signature(*context->symbol, context->instance).returns.front() };
				const auto &type    = bf_body.expressions.at(&source).types.front();
				const auto  payload = type.nullable() ? type.element() : type;
				if (receiver && !value && mf_functions.program.structLayouts.contains(payload)) {
					if (const auto place = structPlace(source)) {
						value = readValue(*place, type);
						const LLVMValueRef address =
						    type.nullable() ? nullable::payloadAddress(ir_builder, mf_functions.valueTypes.get(payload), place->operand) : place->operand;
						structReceiver = packStructReceiver(address, place->owner);
					}
				}
				return { .value = value ? value : lowerExpression(source), .type = type };
			};
			auto lhs = evaluate(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments, !info.rightReceiver);
			if (!lhs.value) return nullptr;
			lhs.value      = snapshot(lhs.type, lhs.value);
			const auto rhs = evaluate(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess, info.rightReceiver);
			if (!rhs.value) return nullptr;
			const cloth::OperatorSelection selection{ .symbol = info.symbol, .instance = info.instance, .rightReceiver = info.rightReceiver };
			return sl_scalars.boolean(compareValues(lhs, rhs, binary.op.getOperator(), &selection, info.negateEquality, binary,
			                                        !info.leftContext && bf_body.isDirectReceiver(*binary.left),
			                                        !info.rightContext && bf_body.isDirectReceiver(*binary.right), structReceiver));
		}
		if (info.range || (info.dispatch && info.dispatch->kind != cloth::DispatchKind::Direct)) throw unsupported();
		const bool selected      = info.symbol && info.symbol->kind == cloth::SymbolKind::Operator;
		const bool rightReceiver = info.rightReceiver;
		const auto operand       = [&] (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &projection, LLVMValueRef evaluated,
		                                bool check, bool receiver) -> OperatorOperand {
			LLVMValueRef value = projection           ? lowerUnaryOperator(source, *projection, evaluated, check) :
			                     selected && receiver ? memberReceiver(source, evaluated) :
			                     evaluated            ? evaluated :
			                                            lowerExpression(source);
			if (!value) return { .value = nullptr, .type = cloth::ResolvedType{} };
			cloth::ResolvedType type = projection ? mf_functions.signature(*projection->symbol, projection->instance).returns.front() :
			                                        bf_body.expressions.at(&source).types.front();
			if (selected && receiver) {
				if (!type.classReference() && !valueReceiver(type)) throw unsupported();
				if (projection && mf_functions.program.structLayouts.contains(type)) value = packStructReceiver(localSlot(type, value), {});
				if (check) checkMemberReceiver(value, type, !projection && bf_body.isDirectReceiver(source), true);
			} else if (selected) {
				const cloth::ResolvedType &parameter = mf_functions.signature(*info.symbol, info.instance).parameters.front();
				value                                = snapshot(parameter, convertValue(value, type, parameter, source));
				type                                 = parameter;
			}
			return { .value = value, .type = std::move(type) };
		};
		const OperatorOperand lhs = operand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments, !rightReceiver);
		if (!lhs.value) return nullptr;
		const OperatorOperand rhs = operand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess, rightReceiver);
		if (!rhs.value) return nullptr;
		const cloth::Operator op = binary.op.getOperator();
		if (selected) {
			const OperatorOperand &self = rightReceiver ? rhs : lhs, &peer = rightReceiver ? lhs : rhs;
			if (!rightReceiver)
				checkMemberReceiver(self.value, self.type, !info.leftContext && bf_body.isDirectReceiver(*binary.left), info.receiverChecks.atAccess);
			if (info.receiverChecks.atAccess && cloth::isEquality(op) && (peer.type.nullable() ? peer.type.element() : peer.type).objectReference())
				validateReference(peer.value, peer.type, false);
			const LLVMValueRef result = callMember(*info.symbol, info.instance, self.value, { peer.value });
			return info.negateEquality ? sl_scalars.boolean(LLVMBuildIsNull(ir_builder, result, "")) : result;
		}
		if (info.types.empty()) throw unsupported();
		const cloth::ResolvedType &type = info.comparisonType ? *info.comparisonType : info.types.front();
		if (!sl_scalars.type(type) || (!cloth::isComparison(op) && !cloth::isNumericBinary(op))) throw unsupported();
		if (cloth::isShift(op)) return sl_scalars.shift(op, lhs.value, rhs.value, type, rhs.type.unsignedInteger());
		const LLVMValueRef a = convertValue(lhs.value, lhs.type, type, *binary.left), b = convertValue(rhs.value, rhs.type, type, *binary.right);
		return sl_scalars.binary(op, a, b, type);
	}

	LLVMValueRef FunctionLowering::compareValues (OperatorOperand left, OperatorOperand right, cloth::Operator op, const cloth::OperatorSelection *selection,
	                                              bool negate, const cloth::Expression &at, bool directLeft, bool directRight, LLVMValueRef structReceiver) {
		const LLVMBasicBlockRef start  = LLVMGetInsertBlock(ir_builder);
		LLVMBasicBlockRef       done   = nullptr;
		LLVMValueRef            absent = nullptr;
		if (left.type.nullable() || right.type.nullable()) {
			const auto unpack = [&] (OperatorOperand &operand) {
				if (!operand.type.nullable()) return LLVMConstAllOnes(LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module)));
				const LLVMValueRef present = sl_scalars.predicate(nullable::presence(ir_builder, operand.value));
				operand.value              = nullable::payload(ir_builder, operand.value);
				operand.type               = operand.type.element();
				return present;
			};
			const LLVMValueRef a = unpack(left), b = unpack(right);
			absent                          = LLVMBuildICmp(ir_builder, op == cloth::ONotEqual ? LLVMIntNE : LLVMIntEQ, a, b, "");
			const LLVMBasicBlockRef present = appendBlock("equality.present");
			done                            = appendBlock("equality.end");
			LLVMBuildCondBr(ir_builder, LLVMBuildAnd(ir_builder, a, b, ""), present, done);
			LLVMPositionBuilderAtEnd(ir_builder, present);
		}
		const bool   reversed = selection && selection->rightReceiver;
		const auto  &receiver = reversed ? right : left, &peer = reversed ? left : right;
		const bool   direct = reversed ? directRight : directLeft;
		LLVMValueRef result = nullptr;
		if (selection) {
			LLVMValueRef self = receiver.value;
			if (mf_functions.program.structLayouts.contains(receiver.type))
				self = structReceiver ? structReceiver : packStructReceiver(localSlot(receiver.type, self), {});
			checkMemberReceiver(self, receiver.type, direct, true);
			if (peer.type.objectReference()) validateReference(peer.value, peer.type, false);
			const auto        &parameter = mf_functions.signature(*selection->symbol, selection->instance).parameters.front();
			const LLVMValueRef argument  = snapshot(parameter, convertValue(peer.value, peer.type, parameter, at));
			result                       = callMember(*selection->symbol, selection->instance, self, { argument });
		} else
			result = compareReferences(left, right, op, directLeft, directRight);
		result = negate ? LLVMBuildIsNull(ir_builder, result, "") : sl_scalars.predicate(result);
		if (!done) return result;
		LLVMBasicBlockRef blocks[] = { start, LLVMGetInsertBlock(ir_builder) };
		LLVMValueRef      values[] = { absent, result };
		LLVMBuildBr(ir_builder, done);
		LLVMPositionBuilderAtEnd(ir_builder, done);
		const LLVMValueRef merged = LLVMBuildPhi(ir_builder, LLVMTypeOf(result), "");
		LLVMAddIncoming(merged, values, blocks, 2);
		return merged;
	}

	LLVMValueRef FunctionLowering::compareReferences (const OperatorOperand &left, const OperatorOperand &right, cloth::Operator op, bool directLeft,
	                                                  bool directRight) const {
		const ObjectAccess a{ .handle = left.value, .directSelf = directLeft }, b{ .handle = right.value, .directSelf = directRight };
		const auto         dispatch = [&] { return mf_functions.dispatch.compare(ir_builder, left.type, op, left.value, right.value, directLeft); };
		if (!mf_functions.program.isNumber(left.type) && !mf_functions.program.isNumber(right.type)) {
			objectData(a);
			objectData(b);
			return dispatch();
		}

		// Only class instances have the Object view. NumberIs also validates both handles before a user comparison.
		const cloth::Symbol &root = cloth::semantic::objectRoot();
		cloth::ResolvedType  object(root.name.getNameKey());
		object.declaration                 = &root;
		const LLVMValueRef      leftObject = numberIs(a, object), rightObject = numberIs(b, object);
		const LLVMBasicBlockRef objects = appendBlock("number.objects"), primitives = appendBlock("number.primitives"), merge = appendBlock("number.compared");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(LLVMBuildAnd(ir_builder, leftObject, rightObject, "")), objects, primitives);

		LLVMPositionBuilderAtEnd(ir_builder, objects);
		const LLVMValueRef compared = dispatch();
		LLVMBuildBr(ir_builder, merge);

		LLVMPositionBuilderAtEnd(ir_builder, primitives);
		const LLVMValueRef same    = equalNumbers(a, b);
		const LLVMValueRef numeric = sl_scalars.boolean(op == cloth::ONotEqual ? LLVMBuildNot(ir_builder, same, "") : same);
		LLVMBuildBr(ir_builder, merge);

		LLVMPositionBuilderAtEnd(ir_builder, merge);
		LLVMBasicBlockRef  paths[]   = { objects, primitives };
		LLVMValueRef       results[] = { compared, numeric };
		const LLVMValueRef result    = LLVMBuildPhi(ir_builder, LLVMTypeOf(compared), "");
		LLVMAddIncoming(result, results, paths, 2);
		return result;
	}

	LLVMValueRef FunctionLowering::handleOrZero (LLVMValueRef value, const cloth::ResolvedType &type) const {
		if (!type.nullable()) return value;
		const LLVMValueRef payload = nullable::payload(ir_builder, value);
		return LLVMBuildSelect(ir_builder, LLVMBuildIsNotNull(ir_builder, nullable::presence(ir_builder, value), ""), payload,
		                       LLVMConstNull(LLVMTypeOf(payload)), "");
	}

	void FunctionLowering::validateReference (LLVMValueRef value, const cloth::ResolvedType &type, bool directSelf) const {
		if (type == cloth::ResolvedType(cloth::KNull)) return;
		const auto payload = type.nullable() ? type.element() : type;
		if (mf_functions.program.isNumber(payload)) {
			numberIs({ .handle = handleOrZero(value, type), .directSelf = directSelf }, payload);
			return;
		}
		if (!type.nullable()) {
			objectData({ .handle = value, .directSelf = directSelf });
			return;
		}
		const LLVMBasicBlockRef check = appendBlock("object.present"), done = appendBlock("object.checked");
		LLVMBuildCondBr(ir_builder, LLVMBuildIsNotNull(ir_builder, nullable::presence(ir_builder, value), ""), check, done);
		LLVMPositionBuilderAtEnd(ir_builder, check);
		objectData({ .handle = nullable::payload(ir_builder, value), .directSelf = directSelf });
		LLVMBuildBr(ir_builder, done);
		LLVMPositionBuilderAtEnd(ir_builder, done);
	}

	LLVMValueRef FunctionLowering::numberIs (const ObjectAccess &value, const cloth::ResolvedType &target) const {
		const LLVMTypeRef byte      = sl_scalars.type(cloth::ResolvedType(cloth::KBoolean));
		const bool        inlineInt = target == cloth::ResolvedType(cloth::KInteger) || mf_functions.program.isNumber(target);
		return objectCall(ir_builder, mf_functions.module, ObjectOperation::NumberIs,
		                  { value.handle, mf_functions.objects.typeTag(target), LLVMConstInt(byte, inlineInt, false),
		                    LLVMConstInt(byte, value.directSelf, false) });
	}

	LLVMValueRef FunctionLowering::equalNumbers (const ObjectAccess &left, const ObjectAccess &right) const {
		const LLVMTypeRef byte = sl_scalars.type(cloth::ResolvedType(cloth::KBoolean));
		return sl_scalars.predicate(
		    objectCall(ir_builder, mf_functions.module, ObjectOperation::NumberEqual,
			           { left.handle, right.handle, LLVMConstInt(byte, left.directSelf, false), LLVMConstInt(byte, right.directSelf, false) }));
	}

	LLVMValueRef FunctionLowering::equalObjects (const ObjectAccess &left, const ObjectAccess &right, const bool nullable, const bool check) const {
		if (check) {
			LLVMBasicBlockRef done = nullptr;
			if (nullable) {
				const LLVMBasicBlockRef present = appendBlock("objects.present");
				done                            = appendBlock("objects.compared");
				const LLVMValueRef rightPresent = LLVMBuildIsNotNull(ir_builder, right.handle, "");
				const LLVMValueRef leftPresent  = LLVMBuildIsNotNull(ir_builder, left.handle, "");
				const LLVMValueRef both         = LLVMBuildAnd(ir_builder, leftPresent, rightPresent, "");
				LLVMBuildCondBr(ir_builder, both, present, done);
				LLVMPositionBuilderAtEnd(ir_builder, present);
			}
			std::ignore = objectData(left);
			std::ignore = objectData(right);
			if (done) {
				LLVMBuildBr(ir_builder, done);
				LLVMPositionBuilderAtEnd(ir_builder, done);
			}
		}
		return LLVMBuildICmp(ir_builder, LLVMIntEQ, left.handle, right.handle, "");
	}

	LLVMValueRef FunctionLowering::formatExpression (const cloth::Expression &expression, const cloth::ProviderSelection &format) {
		if (format.formatter && !format.receiver.nullable() && !format.receiver.array()) {
			const LLVMValueRef self = memberReceiver(expression);
			if (!self) return nullptr;
			checkMemberReceiver(self, format.receiver, bf_body.isDirectReceiver(expression), true);
			return callMember(*format.formatter->symbol, format.formatterInstance, self, {});
		}
		const LLVMValueRef value = lowerExpression(expression);
		return value ? formatValue(format.receiver, value, format, expression) : nullptr;
	}

	LLVMValueRef FunctionLowering::formatValue (const cloth::ResolvedType &type, LLVMValueRef value, const cloth::ProviderSelection &format,
	                                            const cloth::Expression &at, std::string_view nullText) {
		const LLVMModuleRef module = mf_functions.module;
		const LLVMTypeRef   text   = string_value::type(module);
		if (type.nullable()) {
			LLVMBasicBlockRef       absent  = LLVMGetInsertBlock(ir_builder);
			const LLVMBasicBlockRef present = appendBlock("format.present"), done = appendBlock("format.done");
			LLVMBuildCondBr(ir_builder, sl_scalars.predicate(nullable::presence(ir_builder, value)), present, done);
			LLVMPositionBuilderAtEnd(ir_builder, present);
			LLVMValueRef      formatted = formatValue(type.element(), nullable::payload(ir_builder, value), format, at);
			LLVMBasicBlockRef end       = LLVMGetInsertBlock(ir_builder);
			LLVMBuildBr(ir_builder, done);
			LLVMPositionBuilderAtEnd(ir_builder, done);
			LLVMValueRef result = LLVMBuildPhi(ir_builder, text, "");
			LLVMValueRef nil    = string_value::constant(module, nullText);
			LLVMAddIncoming(result, &nil, &absent, 1);
			LLVMAddIncoming(result, &formatted, &end, 1);
			return result;
		}
		if (type.array()) {
			const LLVMTypeRef word    = sl_scalars.type(cloth::ResolvedType(cloth::KUsize));
			const auto        extent  = type.arrayExtent();
			const bool        fixed   = extent && !rows::supported(type);
			value                     = snapshot(type, value);
			const auto          cells = fixed ? growable::Elements{ .data = storeInEntrySlot(value), .length = LLVMConstInt(word, *extent, false) } :
			                                    growable::elements(ir_builder, value);
			cloth::ResolvedType strings(cloth::KString);
			strings.suffixes.emplace_back(cloth::ArraySuffix{});
			const LLVMValueRef slot   = allocateArrayOwner(strings, ArrayLifetimes::Kind::Temporary);
			const auto         cell   = mf_functions.valueTypes.cellLayout(strings.element());
			const auto         append = [&] (LLVMValueRef part) {
				growable::append(ir_builder, module, slot, mf_functions.valueTypes.prepareCell(ir_builder, strings.element(), part), cell);
			};
			append(string_value::constant(module, cloth::toString(cloth::OBracketOpen)));
			LLVMBasicBlockRef       start = LLVMGetInsertBlock(ir_builder);
			const LLVMBasicBlockRef test = appendBlock("format.index"), body = appendBlock("format.element"), done = appendBlock("format.end");
			LLVMBuildBr(ir_builder, test);
			LLVMPositionBuilderAtEnd(ir_builder, test);
			const LLVMValueRef index = LLVMBuildPhi(ir_builder, word, "");
			LLVMValueRef       zero  = LLVMConstNull(word);
			LLVMAddIncoming(index, &zero, &start, 1);
			LLVMBuildCondBr(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntULT, index, cells.length, ""), body, done);
			LLVMPositionBuilderAtEnd(ir_builder, body);
			const auto         scope     = al_arrays.mark();
			const LLVMValueRef separator = string_value::constant(module, std::string(cloth::toString(cloth::OComma)) + " ");
			append(LLVMBuildSelect(ir_builder, LLVMBuildIsNull(ir_builder, index, ""), LLVMConstNull(text), separator, ""));
			const auto         elementType = rows::supported(type) ? rows::openType(type.element()) : type.element();
			auto              &types       = mf_functions.valueTypes;
			const LLVMTypeRef  element     = fixed ? types.localType(elementType) : types.slotType(elementType);
			LLVMValueRef       offset      = index;
			const LLVMValueRef address     = LLVMBuildGEP2(ir_builder, element, cells.data, &offset, 1, "");
			append(formatValue(elementType, types.loadLocal(ir_builder, elementType, address, fixed ? StoragePlace::Value : StoragePlace::Slot), format, at));
			al_arrays.endScope(scope);
			LLVMValueRef      next = LLVMBuildAdd(ir_builder, index, LLVMConstInt(word, 1, false), "");
			LLVMBasicBlockRef end  = LLVMGetInsertBlock(ir_builder);
			LLVMAddIncoming(index, &next, &end, 1);
			LLVMBuildBr(ir_builder, test);
			LLVMPositionBuilderAtEnd(ir_builder, done);
			append(string_value::constant(module, cloth::toString(cloth::OBracketClose)));
			const auto         parts  = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(strings), slot, ""));
			const LLVMValueRef result = storeInEntrySlot(LLVMConstNull(text));
			bl_builtins.call(CLOTH_RT_SYMBOL(text_join), LLVMVoidTypeInContext(LLVMGetModuleContext(module)), { result, parts.data, parts.length });
			return adoptText(LLVMBuildLoad2(ir_builder, text, result, ""));
		}
		if (format.formatter) {
			const LLVMValueRef self = mf_functions.program.structLayouts.contains(type) ? packStructReceiver(localSlot(type, value), {}) : value;
			checkMemberReceiver(self, type, false, true);
			return callMember(*format.formatter->symbol, format.formatterInstance, self, {});
		}
		if (type.objectReference())
			return adoptText(mf_functions.dispatch.format(ir_builder, type, value, bf_body.isDirectReceiver(at), format.callsFormatter));
		if (type == cloth::ResolvedType(cloth::KTypeinfo)) return LLVMBuildLoad2(ir_builder, text, value, "");
		if (type.enumeration()) return bl_builtins.enumName(type, value);
		if (type == cloth::ResolvedType(cloth::KNull)) return string_value::constant(module, nullText);
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Missing checked text formatter", { { .span = at.getSpan(), .text = type.spelling() } });
	}

	LLVMValueRef FunctionLowering::lowerProvider (const cloth::ProviderAccessExpression &expr, const cloth::ExpressionInfo &info,
	                                              const cloth::ProviderSelection &provider) {
		using Kind  = cloth::ProviderKind;
		using Query = cloth::MetadataQuery;
		auto &types = mf_functions.valueTypes;
		if (provider.kind == Kind::Format) return formatExpression(*expr.receiver, provider);
		const LLVMValueRef value = provider.typeReceiver ? nullptr : lowerExpression(*expr.receiver);
		if (!provider.typeReceiver && !value) return nullptr;
		const auto &result = info.types.front();
		if (!std::holds_alternative<std::monostate>(info.numericConstant)) return scalarConstant(sl_scalars.type(result), info.numericConstant);
		switch (provider.kind) {
			case Kind::Type:
				return types.metadata(provider.receiver);
			case Kind::StringSize:
				return string_value::scalarCount(ir_builder, value);
			case Kind::ArraySize:
				return growable::elements(ir_builder, value).length;
			case Kind::StorageSize:
				if (const auto layout = mf_functions.program.storageLayout(provider.receiver))
					return LLVMConstInt(sl_scalars.type(result), layout->size, false);
				break;
			case Kind::EnumName:
				return bl_builtins.enumName(provider.receiver, value);
			case Kind::EnumValues: {
				std::vector<LLVMValueRef> tags;
				const LLVMTypeRef         tag   = sl_scalars.type(provider.receiver);
				const auto                count = cloth::semantic::enumeration(provider.receiver)->cases.size();
				tags.reserve(count);
				for (std::size_t i = 0; i < count; ++i) tags.push_back(LLVMConstInt(tag, i, false));
				return LLVMConstArray2(tag, tags.data(), tags.size());
			}
			case Kind::Metadata: {
				const LLVMTypeRef record = types.metadataType();
				const auto        field  = [&] (unsigned index) {
					return LLVMBuildLoad2(ir_builder, LLVMStructGetTypeAtIndex(record, index), LLVMBuildStructGEP2(ir_builder, record, value, index, ""), "");
				};
				if (!provider.metadata) break;
				const auto query = *provider.metadata;
				if (!bf_body.expressions.at(expr.receiver.get()).representedType) {
					if (query == Query::Element) bl_builtins.guard(LLVMBuildIsNull(ir_builder, field(5), ""), "type metadata requires an array");
					if (query == Query::Extent) bl_builtins.guard(LLVMBuildIsNull(ir_builder, field(6), ""), "type metadata requires a fixed extent");
					if (query == Query::Width) bl_builtins.guard(LLVMBuildIsNull(ir_builder, field(8), ""), "type metadata requires a numeric type");
				}
				switch (query) {
					case Query::Element:
						return field(1);
					case Query::Rank:
						return field(2);
					case Query::Extent:
						return field(3);
					case Query::Width:
						return field(4);
					case Query::IsArray:
						return field(5);
					case Query::HasExtent:
						return field(6);
					case Query::IsUnsigned:
						return field(7);
					case Query::IsNumeric:
						return field(8);
				}
				break;
			}
			default:
				break;
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Missing native implementation for a checked data provider",
		                           { { .span = expr.getSpan(), .text = "data provider used here" } });
	}

}
