// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/target_layout.hpp>
#include <token/token.hpp>

namespace backend::detail {
		namespace {

				using Code         = cde::DiagnosticCode;
				namespace growable = growable_array;
				namespace rows     = rectangular_array;

		}

		LLVMValueRef FunctionLowering::convertRectangular (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination) {
				auto               &types      = mf_functions.valueTypes;
				const LLVMModuleRef module     = mf_functions.module;
				const auto          layout     = rows::layout(module, mf_functions.program, source);
				const LLVMTypeRef   resultType = types.localType(destination);
				if (!resultType || rows::openType(source) != rows::openType(destination))
						throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM rectangular array conversion requires matching row and leaf types");
				if (!rows::supported(source)) {
						const auto         open       = rows::openType(source);
						const LLVMTypeRef  descriptor = types.localType(open);
						const LLVMValueRef owner      = allocateArrayOwner(open, ArrayLifetimes::Kind::Temporary);
						rows::call(ir_builder, module, "cloth_rt_rows_from_flat",
						           { owner, storeInEntrySlot(value), storeInEntrySlot(rows::shape(descriptor, source)), layout.rank, layout.stride, layout.alignment });
						value = LLVMBuildLoad2(ir_builder, descriptor, owner, "");
				}
				if (!rows::supported(destination)) {
						const LLVMValueRef slot     = allocateEntrySlot(ir_builder, resultType);
						const LLVMValueRef expected = rows::shape(LLVMTypeOf(value), destination);
						rows::call(ir_builder, module, "cloth_rt_rows_to_flat", { slot, storeInEntrySlot(value), storeInEntrySlot(expected), layout.rank, layout.stride });
						return LLVMBuildLoad2(ir_builder, resultType, slot, "");
				}
				if (const auto count = destination.arrayExtent()) sl_scalars.checkArrayLength(LLVMBuildExtractValue(ir_builder, value, 1, ""), *count);
				auto dimension = destination.element();
				for (unsigned i = 2; dimension.array(); ++i, dimension = dimension.element()) {
						if (const auto count = dimension.arrayExtent()) {
								LLVMValueRef       extent   = LLVMBuildExtractValue(ir_builder, value, i, "");
								const LLVMValueRef length   = LLVMBuildExtractValue(ir_builder, extent, 0, "");
								const LLVMValueRef known    = LLVMBuildExtractValue(ir_builder, extent, 1, "");
								const LLVMValueRef expected = LLVMConstInt(LLVMTypeOf(length), *count, false);
								sl_scalars.checkArrayLength(LLVMBuildSelect(ir_builder, known, length, expected, ""), *count);
								extent = LLVMBuildInsertValue(ir_builder, extent, expected, 0, "");
								extent = LLVMBuildInsertValue(ir_builder, extent, LLVMConstAllOnes(LLVMTypeOf(known)), 1, "");
								value  = LLVMBuildInsertValue(ir_builder, value, extent, i, "");
						}
				}
				return value;
		}

		LLVMValueRef FunctionLowering::lowerArrayLiteral (const cloth::ArrayLiteral &literal, const cloth::ExpressionInfo &info) {
				struct DynamicElement {
						unsigned     index;
						LLVMValueRef value;
				};

				if (!info.fallsThrough) return lowerUntilExit(literal.elements);
				const cloth::ResolvedType &rt_array = info.types.front();
				const LLVMTypeRef          ty_array = mf_functions.valueTypes.localType(rt_array);
				if (!ty_array)
						throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a fixed array with supported element storage",
						                           { { .span = literal.getSpan(), .text = "unsupported array literal" } });
				if (rows::supported(rt_array)) {
						const LLVMModuleRef module = mf_functions.module;
						const auto          layout = rows::layout(module, mf_functions.program, rt_array);
						const LLVMValueRef  slot   = allocateArrayOwner(rt_array, ArrayLifetimes::Kind::Temporary);
						const LLVMTypeRef   word   = LLVMTypeOf(layout.rank);
						const LLVMValueRef  empty  = LLVMBuildInsertValue(ir_builder, rows::shape(ty_array, rt_array), LLVMConstNull(word), 1, "");
						LLVMBuildStore(ir_builder, empty, slot);
						const auto rowType = rows::openType(rt_array.element());
						if (!literal.elements.empty())
								rows::call(ir_builder, module, "cloth_rt_rows_reserve", { slot, LLVMConstInt(word, literal.elements.size(), false), layout.rank });
						for (size_t i = 0; i < literal.elements.size(); ++i) {
								const LLVMValueRef row = lowerAs(*literal.elements[i], rowType);
								rows::call(ir_builder, module, "cloth_rt_rows_insert",
								           { slot, LLVMConstInt(word, i, false), storeInEntrySlot(row), layout.rank, layout.stride, layout.alignment });
						}
						return LLVMBuildLoad2(ir_builder, ty_array, slot, "");
				}
				const cloth::ResolvedType   rt_element = rt_array.element();
				const LLVMTypeRef           ty_element = LLVMGetElementType(ty_array);
				std::vector<LLVMValueRef>   v_constants;
				std::vector<DynamicElement> v_dynamic;
				v_constants.reserve(literal.elements.size());
				for (const cloth::ExpressionPtr &ep_element : literal.elements) {
						LLVMValueRef ir_element = snapshot(rt_element, lowerAs(*ep_element, rt_element));
						if (!LLVMIsConstant(ir_element)) {
								v_dynamic.push_back({ .index = static_cast<unsigned>(v_constants.size()), .value = ir_element });
								ir_element = LLVMConstNull(ty_element);
						}
						v_constants.push_back(ir_element);
				}
				// Building one constant avoids retaining a full intermediate array for every literal element.
				LLVMValueRef ir_array = LLVMConstArray2(ty_element, v_constants.data(), v_constants.size());
				for (const DynamicElement &de_element : v_dynamic) ir_array = LLVMBuildInsertValue(ir_builder, ir_array, de_element.value, de_element.index, "");
				return ir_array;
		}

		LLVMValueRef FunctionLowering::lowerArrayOffset (const cloth::Expression &index, LLVMTypeRef arrayType) {
				const LLVMValueRef ir_index = lowerExpression(index);
				if (!ir_index) return nullptr;
				const cloth::ResolvedType &rt_index = bf_body.expressions.at(&index).types.front();
				return sl_scalars.checkedArrayIndex(ir_index, rt_index.unsignedInteger(), LLVMGetArrayLength2(arrayType));
		}

		LLVMValueRef FunctionLowering::arrayElementAddress (LLVMTypeRef arrayType, LLVMValueRef slot, LLVMValueRef offset) const {
				LLVMValueRef v_indices[] = { LLVMConstNull(LLVMTypeOf(offset)), offset };
				return LLVMBuildGEP2(ir_builder, arrayType, slot, v_indices, 2, "");
		}

		ArrayBuffer FunctionLowering::lowerArrayBuffer (const cloth::Expression &operand, AddressUse use, bool needCells, const OperatorOperand *captured) {
				const cloth::ResolvedType &rt_operand = captured ? captured->type : bf_body.expressions.at(&operand).types.front();
				LLVMValueRef               evaluated  = captured ? captured->value : nullptr;
				const LLVMValueRef         ir_true    = LLVMConstAllOnes(LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module)));
				if (growable::ownsBuffer(rt_operand)) {
						if (!evaluated) evaluated = lowerExpression(operand);
						const LoweredValue *lv_local = captured ? nullptr : namedLocal(operand);
						// A mutable receiver can be resized or replaced while its captured elements are still in use.
						if (needCells && use == AddressUse::ReadOnly && (!lv_local || lv_local->storage == ValueStorage::MutableSlot)) {
								const LLVMValueRef ir_copy = ownArray(rt_operand, evaluated, ArrayLifetimes::Kind::Temporary);
								evaluated                  = LLVMBuildLoad2(ir_builder, LLVMTypeOf(evaluated), ir_copy, "");
						}
						LLVMValueRef ir_present = ir_true;
						if (rt_operand.nullable()) {
								ir_present = sl_scalars.predicate(nullable::presence(ir_builder, evaluated));
								evaluated  = nullable::payload(ir_builder, evaluated);
						}
						const growable::Elements elements = growable::elements(ir_builder, evaluated);
						return { .address = needCells ? elements.data : nullptr, .present = ir_present, .length = elements.length, .descriptor = evaluated };
				}
				const bool                b_nullable = rt_operand.nullable();
				const cloth::ResolvedType rt_payload = b_nullable ? rt_operand.element() : rt_operand;
				const LLVMTypeRef         ty_buffer  = mf_functions.valueTypes.localType(rt_payload);
				const LLVMValueRef        ir_length  = LLVMConstInt(sl_scalars.type(cloth::ResolvedType(cloth::KUsize)), LLVMGetArrayLength2(ty_buffer), false);
				// A shape-only comparison needs effects, presence and length. A mutable slot's tag can be read immediately.
				// A snapshot of descriptor-bearing cells has a different stride from the physical buffer.
				if (!evaluated && (!needCells || mf_functions.valueTypes.slotType(rt_payload) == ty_buffer)) {
						if (const auto address = tryArrayAddress(operand, { .use = needCells ? use : AddressUse::Read, .immediateRead = true })) {
								const LLVMValueRef ir_slot = address->operand;
								if (!b_nullable) return { .address = needCells ? ir_slot : nullptr, .present = ir_true, .length = ir_length };
								return { .address = needCells ? nullable::payloadAddress(ir_builder, ty_buffer, ir_slot) : nullptr,
										     .present = sl_scalars.predicate(nullable::loadPresence(ir_builder, ir_slot)),
										     .length  = ir_length };
						}
				}
				if (!evaluated) evaluated = lowerExpression(operand);
				if (needCells && use == AddressUse::ReadOnly) evaluated = snapshot(rt_operand, evaluated);
				const LLVMValueRef ir_present = b_nullable ? sl_scalars.predicate(nullable::presence(ir_builder, evaluated)) : ir_true;
				const LLVMValueRef ir_slot    = needCells ? storeInEntrySlot(b_nullable ? nullable::payload(ir_builder, evaluated) : evaluated) : nullptr;
				return { .address = ir_slot, .present = ir_present, .length = ir_length };
		}

		LLVMValueRef FunctionLowering::tryLowerArrayEquality (const cloth::BinaryExpression &binary, LLVMValueRef left, const cloth::ResolvedType &leftType,
		                                                      const cloth::ResolvedType &rightType) {
				if (!cloth::semantic::hasArrayShape(leftType) || !cloth::semantic::hasArrayShape(rightType)) return nullptr;
				const cloth::ResolvedType          rt_left  = leftType.nullable() ? leftType.element() : leftType;
				const cloth::ResolvedType          rt_right = rightType.nullable() ? rightType.element() : rightType;
				const std::optional<std::uint64_t> opt_left = rt_left.arrayExtent(), opt_right = rt_right.arrayExtent();
				if ((!opt_left && !growable::ownsBuffer(rt_left)) || (!opt_right && !growable::ownsBuffer(rt_right))) return nullptr;
				const bool rectangular = rows::supported(rt_left) || rows::supported(rt_right);
				if (rectangular && rows::openType(rt_left) != rows::openType(rt_right)) return nullptr;
				cloth::ResolvedType rt_leaf = rt_left;
				rt_leaf.suffixes.clear();
				const cloth::ResolvedType *rt_endpoint = cloth::semantic::rangeEndpoint(rt_leaf);
				const auto                &info        = bf_body.expressions.at(&binary);
				if (!info.elementEquality && !info.nestedEqualityMayCall && !(rt_endpoint && rt_endpoint->integer()) && !sl_scalars.type(rt_leaf) &&
				    !rt_leaf.objectReference() && rt_leaf != cloth::ResolvedType(cloth::KString))
						return nullptr;

				const LLVMTypeRef ty_left = mf_functions.valueTypes.localType(rt_left), ty_right = mf_functions.valueTypes.localType(rt_right);
				if (!ty_left || !ty_right) return nullptr;
				const bool b_growable = rectangular || !opt_left || !opt_right;
				// A fixed shape mismatch or a known empty operand needs no cells, even if the other operand has effects.
				const bool       b_differentShapes = !b_growable && ty_left != ty_right;
				const bool       b_needCells       = !b_differentShapes && opt_left != 0 && opt_right != 0;
				const AddressUse au_left = !info.nestedEqualityMayCall && !info.rightContext && namedLocal(*binary.right) ? AddressUse::Read : AddressUse::ReadOnly;
				const auto       buffer = [&] (const cloth::Expression &source, const cloth::ResolvedType &type, const std::optional<cloth::OperatorSelection> &context,
                                 LLVMValueRef value, bool check, AddressUse use) {
            if (context) value = lowerUnaryOperator(source, *context, value, check);
            if (rectangular) {
                auto open = rows::openType(type.nullable() ? type.element() : type);
                if (type.nullable()) open.suffixes.emplace_back(cloth::NullableSuffix{});
                if (open != type) {
                    if (!value) value = lowerExpression(source);
                    const OperatorOperand captured{ .value = convertValue(value, type, open, source), .type = open };
                    return lowerArrayBuffer(source, use, b_needCells, &captured);
                }
            }
            if (!value) return lowerArrayBuffer(source, use, b_needCells);
            const OperatorOperand captured{ .value = value, .type = type };
            return lowerArrayBuffer(source, use, b_needCells, &captured);
				};
				const ArrayBuffer ab_left  = buffer(*binary.left, leftType, info.leftContext, left, info.receiverChecks.beforeArguments, au_left);
				const ArrayBuffer ab_right = buffer(*binary.right, rightType, info.rightContext, nullptr, info.receiverChecks.atAccess,
				                                    info.nestedEqualityMayCall ? AddressUse::ReadOnly : AddressUse::Read);
				if (b_differentShapes) return LLVMBuildNot(ir_builder, LLVMBuildOr(ir_builder, ab_left.present, ab_right.present, ""), "");
				return equalArrayBuffers(rectangular ? rows::openType(rt_left) :
				                         !opt_right  ? rt_right :
				                                       rt_left,
				                         ab_left, ab_right, leftType.nullable() || rightType.nullable(), info, binary);
		}

		LLVMValueRef FunctionLowering::equalArrayBuffers (const cloth::ResolvedType &type, const ArrayBuffer &left, const ArrayBuffer &right,
		                                                  const bool checkPresence, const cloth::ExpressionInfo &info, const cloth::Expression &at) {
				const LLVMValueRef ir_samePresence = LLVMBuildICmp(ir_builder, LLVMIntEQ, left.present, right.present, "");
				LLVMValueRef       ir_enter        = checkPresence ? LLVMBuildAnd(ir_builder, left.present, right.present, "") : nullptr;
				LLVMValueRef       ir_skipped      = ir_samePresence;
				LLVMValueRef       ir_length       = left.length;
				// Walk contiguous dimensions in one loop. A nullable row has its own tag and starts a new comparison.
				cloth::ResolvedType rt_element  = type.element();
				const bool          rectangular = rows::supported(type);
				if (!rectangular)
						while (rt_element.array()) rt_element.suffixes.pop_back();
				const LLVMTypeRef ty_element = mf_functions.valueTypes.localType(rt_element);
				const LLVMTypeRef ty_offset  = LLVMTypeOf(ir_length);
				std::uint64_t     u64_extent = 0;
				if (growable::ownsBuffer(type)) {
						LLVMValueRef ir_sameLength = LLVMBuildICmp(ir_builder, LLVMIntEQ, left.length, right.length, "");
						if (rectangular) {
								for (unsigned i = 2; i < LLVMCountStructElementTypes(LLVMTypeOf(left.descriptor)) - 2; ++i) {
										const auto a = LLVMBuildExtractValue(ir_builder, left.descriptor, i, ""), b = LLVMBuildExtractValue(ir_builder, right.descriptor, i, "");
										const LLVMValueRef known =
										    LLVMBuildAnd(ir_builder, LLVMBuildExtractValue(ir_builder, a, 1, ""), LLVMBuildExtractValue(ir_builder, b, 1, ""), "");
										const LLVMValueRef same =
										    LLVMBuildICmp(ir_builder, LLVMIntEQ, LLVMBuildExtractValue(ir_builder, a, 0, ""), LLVMBuildExtractValue(ir_builder, b, 0, ""), "");
										ir_sameLength = LLVMBuildAnd(ir_builder, ir_sameLength, LLVMBuildOr(ir_builder, LLVMBuildNot(ir_builder, known, ""), same, ""), "");
								}
						}
						ir_skipped = ir_enter ? LLVMBuildSelect(ir_builder, ir_enter, ir_sameLength, ir_samePresence, "") : ir_sameLength;
						if (!left.address || !right.address) return ir_skipped;
						const LLVMValueRef ir_hasCells = LLVMBuildAnd(ir_builder, ir_sameLength, LLVMBuildIsNotNull(ir_builder, ir_length, ""), "");
						ir_enter                       = ir_enter ? LLVMBuildAnd(ir_builder, ir_enter, ir_hasCells, "") : ir_hasCells;
				} else {
						// Equality can have effects even when an element occupies zero bytes.
						u64_extent = 1;
						for (LLVMTypeRef row = mf_functions.valueTypes.localType(type); row != ty_element; row = LLVMGetElementType(row))
								u64_extent *= LLVMGetArrayLength2(row);
						if (!u64_extent) return ir_samePresence;
						ir_length = LLVMConstInt(ty_offset, u64_extent, false);
				}
				// A zero extent supplies the element stride for a runtime-sized buffer. The loop bound is its captured length.
				const LLVMTypeRef       ty_array   = LLVMArrayType2(ty_element, u64_extent);
				const LLVMBasicBlockRef bb_start   = LLVMGetInsertBlock(ir_builder);
				const LLVMBasicBlockRef bb_compare = appendBlock("array.equal.element");
				const LLVMBasicBlockRef bb_end     = appendBlock("array.equal.end");
				if (ir_enter) {
						LLVMBuildCondBr(ir_builder, ir_enter, bb_compare, bb_end);
				} else {
						LLVMBuildBr(ir_builder, bb_compare);
				}
				LLVMPositionBuilderAtEnd(ir_builder, bb_compare);
				const LLVMValueRef ir_offset = LLVMBuildPhi(ir_builder, ty_offset, "");
				const auto         cellAt    = [&] (const ArrayBuffer &buffer) {
            const LLVMTypeRef array = buffer.descriptor ? LLVMArrayType2(mf_functions.valueTypes.slotType(rt_element), u64_extent) : ty_array;
            return arrayElementAddress(array, buffer.address, ir_offset);
				};
				const LLVMValueRef ir_leftCell  = cellAt(left);
				const LLVMValueRef ir_rightCell = cellAt(right);
				LLVMValueRef       ir_equal     = nullptr;
				if (rectangular) {
						const auto rowAt = [&] (LLVMValueRef cell) -> ArrayBuffer {
								const LLVMValueRef descriptor = LLVMBuildLoad2(ir_builder, ty_element, cell, "");
								const auto         elements   = growable::elements(ir_builder, descriptor);
								return { .address = elements.data, .present = LLVMConstAllOnes(LLVMTypeOf(left.present)), .length = elements.length, .descriptor = descriptor };
						};
						ir_equal = equalArrayBuffers(rt_element, rowAt(ir_leftCell), rowAt(ir_rightCell), false, info, at);
				} else if (cloth::semantic::hasArrayShape(rt_element)) {
						const cloth::ResolvedType rt_row = rt_element.element();
						const LLVMTypeRef         ty_row = mf_functions.valueTypes.localType(rt_row);
						const auto                rowAt  = [&] (LLVMValueRef cell) -> ArrayBuffer {
                return { .address = nullable::payloadAddress(ir_builder, ty_row, cell),
										                     .present = sl_scalars.predicate(nullable::loadPresence(ir_builder, cell)),
										                     .length  = LLVMConstInt(ty_offset, LLVMGetArrayLength2(ty_row), false) };
						};
						const ArrayBuffer ab_left = rowAt(ir_leftCell), ab_right = rowAt(ir_rightCell);
						ir_equal = equalArrayBuffers(rt_row, ab_left, ab_right, true, info, at);
				} else {
						const LLVMValueRef ir_left =
						    mf_functions.valueTypes.loadLocal(ir_builder, rt_element, ir_leftCell, left.descriptor ? StoragePlace::Slot : StoragePlace::Value);
						const LLVMValueRef ir_right =
						    mf_functions.valueTypes.loadLocal(ir_builder, rt_element, ir_rightCell, right.descriptor ? StoragePlace::Slot : StoragePlace::Value);
						if (info.elementEquality || info.nestedEqualityMayCall)
								ir_equal = compareValues({ .value = ir_left, .type = rt_element }, { .value = ir_right, .type = rt_element }, cloth::OEqual,
								                         info.elementEquality ? &*info.elementEquality : nullptr, false, at);
						else if ((rt_element.nullable() ? rt_element.element() : rt_element) == cloth::ResolvedType(cloth::KString))
								ir_equal = bl_builtins.equalText(ir_left, ir_right, rt_element.nullable());
						else if (mf_functions.program.isNumber(rt_element.nullable() ? rt_element.element() : rt_element))
								ir_equal = equalNumbers({ .handle = handleOrZero(ir_left, rt_element), .directSelf = false },
								                        { .handle = handleOrZero(ir_right, rt_element), .directSelf = false });
						else if ((rt_element.nullable() ? rt_element.element() : rt_element).objectReference())
								ir_equal = equalObjects({ .handle = handleOrZero(ir_left, rt_element), .directSelf = false },
								                        { .handle = handleOrZero(ir_right, rt_element), .directSelf = false }, rt_element.nullable(), true);
						else if (cloth::semantic::rangeEndpoint(rt_element))
								ir_equal = RangeValue::equalPackedIntegers(ir_builder, ir_left, ir_right, rt_element.nullable());
						else
								ir_equal = sl_scalars.compare(cloth::OEqual, ir_left, ir_right, rt_element);
				}
				const LLVMValueRef ir_next     = LLVMBuildAdd(ir_builder, ir_offset, LLVMConstInt(ty_offset, 1, false), "");
				LLVMValueRef       v_offsets[] = { LLVMConstNull(ty_offset), ir_next };
				LLVMBasicBlockRef  v_blocks[]  = { bb_start, LLVMGetInsertBlock(ir_builder) };
				LLVMAddIncoming(ir_offset, v_offsets, v_blocks, 2);
				const LLVMValueRef ir_more = LLVMBuildICmp(ir_builder, LLVMIntNE, ir_next, ir_length, "");
				LLVMBuildCondBr(ir_builder, LLVMBuildAnd(ir_builder, ir_equal, ir_more, ""), bb_compare, bb_end);
				LLVMPositionBuilderAtEnd(ir_builder, bb_end);
				if (!ir_enter) return ir_equal;
				const LLVMValueRef ir_result   = LLVMBuildPhi(ir_builder, LLVMTypeOf(ir_equal), "");
				LLVMValueRef       v_results[] = { ir_skipped, ir_equal };
				LLVMAddIncoming(ir_result, v_results, v_blocks, 2);
				return ir_result;
		}

		LLVMValueRef FunctionLowering::lowerIndex (const cloth::IndexExpression &index, const cloth::ExpressionInfo &info) {
				const cloth::ExpressionInfo &ei_array = bf_body.expressions.at(index.array.get());
				if (!ei_array.fallsThrough) return lowerExpression(*index.array);
				if (growable::ownsBuffer(ei_array.types.front())) return lowerGrowableIndex(index, ei_array.types.front().element(), info.types.front());
				const AddressUse   use       = arrayReadSlot(*index.index);
				const auto         buffer    = tryArrayAddress(*index.array, { .use = use, .immediateRead = true });
				const LLVMValueRef ir_buffer = buffer ? buffer->operand : nullptr;
				LLVMValueRef       ir_array  = ir_buffer ? nullptr : lowerExpression(*index.array);
				if (!ir_buffer && !ir_array) return nullptr;
				if (ir_array && use == AddressUse::ReadOnly) ir_array = snapshot(ei_array.types.front(), ir_array);
				const LLVMTypeRef  ty_array  = ir_buffer ? mf_functions.valueTypes.slotType(ei_array.types.front()) : LLVMTypeOf(ir_array);
				const LLVMValueRef ir_offset = lowerArrayOffset(*index.index, ty_array);
				if (!ir_offset) return nullptr;
				const cloth::ResolvedType rt_element = ei_array.types.front().element();
				if (ir_array && LLVMIsAConstantInt(ir_offset)) {
						const std::uint64_t u64_offset = LLVMConstIntGetZExtValue(ir_offset);
						if (u64_offset < LLVMGetArrayLength2(ty_array) && u64_offset <= UINT_MAX) {
								const LLVMValueRef ir_element = LLVMBuildExtractValue(ir_builder, ir_array, static_cast<unsigned>(u64_offset), "");
								return readValue({ .operand = ir_element, .type = rt_element, .storage = ValueStorage::Direct }, info.types.front());
						}
				}
				// Keep the receiver's value from before index evaluation, even if the index reassigns the local.
				const LLVMValueRef ir_slot    = ir_buffer ? ir_buffer : storeInEntrySlot(ir_array);
				const LLVMValueRef ir_address = arrayElementAddress(ty_array, ir_slot, ir_offset);
				if (!ir_buffer) {
						const LLVMValueRef ir_element = LLVMBuildLoad2(ir_builder, LLVMGetElementType(ty_array), ir_address, "");
						return readValue({ .operand = ir_element, .type = rt_element, .storage = ValueStorage::Direct }, info.types.front());
				}
				return readValue({ .operand = ir_address, .type = rt_element, .storage = ValueStorage::ReadOnlySlot, .place = arrayElementPlace(rt_element) },
				                 info.types.front());
		}

		void FunctionLowering::assignArray (LLVMValueRef slot, const cloth::ResolvedType &type, LLVMValueRef value, LLVMValueRef witness) const {
				if (!growable::ownsBuffer(type)) return mf_functions.valueTypes.storeLocal(ir_builder, type, slot, value, StoragePlace::Value);
				const LLVMValueRef        fieldSlot  = slot;
				const bool                b_nullable = type.nullable();
				const cloth::ResolvedType rt_array   = b_nullable ? type.element() : type;
				if (b_nullable) {
						const LLVMValueRef ir_present = nullable::presence(ir_builder, value);
						LLVMBuildStore(ir_builder, ir_present, slot);
						slot  = nullable::payloadAddress(ir_builder, mf_functions.valueTypes.localType(rt_array), slot);
						value = nullable::payload(ir_builder, value);
						value = LLVMBuildSelect(ir_builder, sl_scalars.predicate(ir_present), value, LLVMConstNull(LLVMTypeOf(value)), "");
				}
				if (rows::supported(rt_array)) {
						const auto layout = rows::layout(mf_functions.module, mf_functions.program, rt_array);
						rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_assign",
						           { slot, storeInEntrySlot(value), layout.rank, layout.stride, layout.alignment });
				} else {
						const growable::Elements elements = growable::elements(ir_builder, value);
						growable::assign(ir_builder, mf_functions.module, slot, elements.data, elements.length, mf_functions.valueTypes.cellLayout(rt_array.element()),
						                 mf_functions.valueTypes.cellOperations(rt_array.element()));
				}
				if (witness) mf_functions.valueTypes.updateGrowableWitness(ir_builder, type, fieldSlot, witness);
		}

		LLVMValueRef FunctionLowering::allocateArrayOwner (const cloth::ResolvedType &type, ArrayLifetimes::Kind kind) {
				const auto array = type.nullable() ? type.element() : type;
				if (!growable::supported(array) || mf_functions.valueTypes.cellOperations(array.element()))
						return al_arrays.own(mf_functions.valueTypes.localType(type), kind, false, mf_functions.valueTypes.bufferDisposer(type));
				const bool        b_nullable    = type.nullable();
				const LLVMTypeRef ty_descriptor = mf_functions.valueTypes.localType(b_nullable ? type.element() : type);
				return al_arrays.own(ty_descriptor, kind, b_nullable);
		}

		LLVMValueRef FunctionLowering::ownArray (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind) {
				const LLVMValueRef ir_slot = allocateArrayOwner(type, kind);
				assignArray(ir_slot, type, value);
				return ir_slot;
		}

		LLVMValueRef FunctionLowering::lowerGrowableIndex (const cloth::IndexExpression &index, const cloth::ResolvedType &element,
		                                                   const cloth::ResolvedType &view) {
				const ArrayBuffer  elements = lowerArrayBuffer(*index.array, arrayReadSlot(*index.index));
				const LLVMValueRef ir_index = lowerExpression(*index.index);
				if (!ir_index) return nullptr;
				const cloth::ResolvedType &rt_index   = bf_body.expressions.at(index.index.get()).types.front();
				LLVMValueRef               ir_offset  = sl_scalars.checkedArrayIndex(ir_index, rt_index.unsignedInteger(), elements.length);
				const auto                 stored     = element.array() ? rows::openType(element) : element;
				const LLVMTypeRef          ty_element = mf_functions.valueTypes.slotType(stored);
				const LLVMValueRef         ir_cell    = LLVMBuildGEP2(ir_builder, ty_element, elements.address, &ir_offset, 1, "");
				if (element.array()) return convertValue(LLVMBuildLoad2(ir_builder, ty_element, ir_cell, ""), stored, view, index);
				return readValue({ .operand = ir_cell, .type = element, .storage = ValueStorage::ReadOnlySlot }, view);
		}

		LLVMValueRef FunctionLowering::lowerArrayMutation (const cloth::MemberCallExpression &call, cloth::ArrayMutation operation) {
				const cloth::ExpressionInfo &ei_receiver = bf_body.expressions.at(call.receiver.get());
				if (!ei_receiver.fallsThrough) return lowerExpression(*call.receiver);
				const cloth::ResolvedType &rt_array = ei_receiver.types.front();
				if (!growable::ownsBuffer(rt_array))
						throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering does not support this array mutation",
						                           { { .span = call.getSpan(), .text = "unsupported array mutation" } });
				if (operation == cloth::ArrayMutation::Reserve) {
						std::vector<const cloth::IndexExpression *> path;
						const auto                                 &base = indexRoot(*call.receiver, path);
						if (!path.empty() && rows::supported(bf_body.expressions.at(&base).types.front())) {
								if (const auto root = writableArray(base)) {
										std::vector<LLVMValueRef> offsets;
										if (!rowOffsets(*root, path, offsets)) return nullptr;
										const LLVMValueRef count = lowerAs(*call.suppliedArguments.front().expression, cloth::ResolvedType(cloth::KUsize));
										if (!count) return nullptr;
										const LLVMValueRef slot = rowAddress(*root, offsets);
										if (rows::supported(rt_array)) {
												const auto layout = rows::layout(mf_functions.module, mf_functions.program, rt_array);
												rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_reserve", { slot, count, layout.rank });
										} else {
												growable::reserve(ir_builder, mf_functions.module, slot, count, mf_functions.valueTypes.cellLayout(rt_array.element()));
										}
										return nullptr;
								}
						}
				}
				const auto lv_local    = writableArray(*call.receiver);
				const auto payloadSlot = [&] (LLVMValueRef slot) {
						return lv_local->type.nullable() ? nullable::payloadAddress(ir_builder, mf_functions.valueTypes.localType(rt_array), slot) : slot;
				};
				LLVMValueRef              ir_slot    = lv_local && lv_local->storage == ValueStorage::MutableSlot ?
				                                           payloadSlot(lv_local->operand) :
				                                           ownArray(rt_array, lowerExpression(*call.receiver), ArrayLifetimes::Kind::Temporary);
				const cloth::ResolvedType rt_element = rt_array.element();
				const cloth::ResolvedType rt_word(cloth::KUsize);
				const LLVMModuleRef       mod_module = mf_functions.module;
				const auto                argument   = [&] (std::size_t index, const cloth::ResolvedType &type) {
            const LLVMValueRef value = lowerAs(*call.suppliedArguments[index].expression, type);
            if (value && index + 1 == call.suppliedArguments.size() && lv_local) {
                if (lv_local->owner.guarded() || bf_body.expressions.at(&call).receiverChecks.atAccess) checkOwner(lv_local->owner);
                if (lv_local->reload) ir_slot = payloadSlot(lv_local->address().operand);
            }
            return value;
				};
				LLVMValueRef result = nullptr;
				if (rows::supported(rt_array)) {
						const auto layout  = rows::layout(mod_module, mf_functions.program, rt_array);
						const auto rowType = rows::openType(rt_element);
						switch (operation) {
								case cloth::ArrayMutation::Append:
								case cloth::ArrayMutation::Insert: {
										const bool   insert = operation == cloth::ArrayMutation::Insert;
										LLVMValueRef index  = insert ? argument(0, rt_word) : nullptr;
										if (insert && !index) return nullptr;
										const LLVMValueRef row = argument(insert ? 1 : 0, rowType);
										if (!row) return nullptr;
										if (!insert)
												index = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(rt_array), ir_slot, "")).length;
										rows::call(ir_builder, mod_module, "cloth_rt_rows_insert",
										           { ir_slot, index, storeInEntrySlot(row), layout.rank, layout.stride, layout.alignment });
										break;
								}
								case cloth::ArrayMutation::RemoveAt: {
										const LLVMValueRef index = argument(0, rt_word);
										if (!index) return nullptr;
										const LLVMValueRef removed = allocateArrayOwner(rowType, ArrayLifetimes::Kind::Temporary);
										rows::call(ir_builder, mod_module, "cloth_rt_rows_remove", { ir_slot, index, removed, layout.rank });
										result = convertValue(LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(rowType), removed, ""), rowType, rt_element, call);
										break;
								}
								case cloth::ArrayMutation::Clear:
										rows::call(ir_builder, mod_module, "cloth_rt_rows_clear", { ir_slot, layout.rank });
										break;
								case cloth::ArrayMutation::Reserve:
										if (const LLVMValueRef count = argument(0, rt_word))
												rows::call(ir_builder, mod_module, "cloth_rt_rows_reserve", { ir_slot, count, layout.rank });
										return nullptr;
						}
				} else {
						const cloth::StorageLayout sl_cell = mf_functions.valueTypes.cellLayout(rt_element);
						switch (operation) {
								case cloth::ArrayMutation::Append: {
										const LLVMValueRef ir_cell = argument(0, rt_element);
										if (!ir_cell) return nullptr;
										growable::append(ir_builder, mod_module, ir_slot, mf_functions.valueTypes.prepareCell(ir_builder, rt_element, ir_cell), sl_cell);
										break;
								}
								case cloth::ArrayMutation::Insert: {
										const LLVMValueRef ir_index = argument(0, rt_word);
										if (!ir_index) return nullptr;
										const LLVMValueRef ir_cell = argument(1, rt_element);
										if (!ir_cell) return nullptr;
										growable::insert(ir_builder, mod_module, ir_slot, ir_index, mf_functions.valueTypes.prepareCell(ir_builder, rt_element, ir_cell), sl_cell);
										break;
								}
								case cloth::ArrayMutation::RemoveAt: {
										const LLVMValueRef ir_index = argument(0, rt_word);
										if (!ir_index) return nullptr;
										const LLVMValueRef removed = allocateEntrySlot(ir_builder, mf_functions.valueTypes.slotType(rt_element));
										growable::removeAt(ir_builder, mod_module, ir_slot, ir_index, removed, sl_cell);
										result = adoptResults(mf_functions.valueTypes.takeCell(ir_builder, rt_element, removed), std::span(&rt_element, 1));
										break;
								}
								case cloth::ArrayMutation::Clear:
										growable::clear(ir_builder, mod_module, ir_slot, mf_functions.valueTypes.cellOperations(rt_element));
										break;
								case cloth::ArrayMutation::Reserve:
										if (const LLVMValueRef ir_minimum = argument(0, rt_word)) growable::reserve(ir_builder, mod_module, ir_slot, ir_minimum, sl_cell);
										return nullptr;
						}
				}
				if (lv_local && lv_local->witness) {
						const SlotAddress field = lv_local->address();
						mf_functions.valueTypes.updateGrowableWitness(ir_builder, lv_local->type, field.operand, field.witness);
				}
				return result;
		}

}
