// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>

namespace {

		using backend::test::checkProgram;
		using backend::test::nativeTargetWidths;

		TEST (BackendLowering, NullableFixedArrayLocalsStorePresenceBeforeTheAlignedBuffer) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = read(1);
fn<int> read(final usize index) {
    usize[2]? pair = [0, 42];
    if (pair == null) return 1;
    return pair[index] -> int;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_read = LLVMGetNamedFunction(lm_module.get(), "cloth.read");
						ASSERT_NE(fn_read, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_read));
						ASSERT_NE(LLVMIsAAllocaInst(ir_slot), nullptr);
						const LLVMTypeRef ty_local = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_local), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_local), 2u);
						const LLVMContextRef ctx_context = LLVMGetModuleContext(lm_module.get());
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_local, 0), LLVMInt8TypeInContext(ctx_context));
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_local, 1), LLVMArrayType2(LLVMIntTypeInContext(ctx_context, u_bits), 2));
						const LLVMTargetDataRef td_target = LLVMGetModuleDataLayout(lm_module.get());
						const unsigned          u_word    = u_bits / 8;
						EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_local, 1), u_word);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_local), u_word);
						EXPECT_EQ(LLVMABISizeOfType(td_target, ty_local), 3u * u_word);
				}
		}

		TEST (BackendLowering, NullableFixedArraySizeIncludesItsPresenceByte) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program =
						    checkProgram("fn<int> main() { unsigned int<8>[4294967295]? bytes = null; return 42; }", { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(checkProgram("fn<int> main() = 42;", { .sizeBits = u_bits }));
						backend::detail::ValueTypes  vt_types(lm_module.get(), cp_program);
						ASSERT_EQ(cp_program.localTypes.size(), 1u);
						const cloth::ResolvedType &rt_nullable = cp_program.localTypes.begin()->second;
						EXPECT_NE(vt_types.localType(rt_nullable.element()), nullptr);
						EXPECT_EQ(vt_types.localType(rt_nullable) != nullptr, u_bits == 64);
				}
		}

		TEST (BackendLowering, FixedArrayReadsAndWritesUseTheCheckedElementStrideOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program = checkProgram(R"(fn<int> main() = replace(1, 42);
fn<int> replace(final usize index, final int<12> next) { int<12>[2] values = [7, 9]; values[index] = next; return values[index] -> int; })",
						                                                      { .sizeBits = u_bits });
						const auto                  it_array =
						    std::ranges::find_if(cp_program.localTypes, [] (const decltype(cp_program.localTypes)::value_type &entry) { return entry.second.array(); });
						ASSERT_NE(it_array, cp_program.localTypes.end());
						EXPECT_EQ(it_array->second.arrayExtent(), 2u);
						const cloth::StorageLayout   sl_data = cp_program.arrayDataLayout(it_array->second, 2).value();
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTargetDataRef td_target  = LLVMGetModuleDataLayout(lm_module.get());
						const LLVMValueRef      fn_replace = LLVMGetNamedFunction(lm_module.get(), "cloth.replace");
						ASSERT_NE(fn_replace, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_replace));
						ASSERT_NE(ir_slot, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_array = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_array), LLVMArrayTypeKind);
						EXPECT_EQ(LLVMGetArrayLength2(ty_array), 2u);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMGetElementType(ty_array)), 12u);
						EXPECT_EQ(LLVMABISizeOfType(td_target, LLVMGetElementType(ty_array)), 2u);
						EXPECT_EQ(LLVMABISizeOfType(td_target, ty_array), sl_data.size);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_array), sl_data.alignment);
						ASSERT_EQ(sl_data, (cloth::StorageLayout{ 4u, 2u }));
						unsigned u_reads  = 0;
						unsigned u_writes = 0;
						for (LLVMBasicBlockRef bb_block = LLVMGetFirstBasicBlock(fn_replace); bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
								for (LLVMValueRef ir_inst = LLVMGetFirstInstruction(bb_block); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
										if (LLVMGetInstructionOpcode(ir_inst) != LLVMGetElementPtr) continue;
										EXPECT_EQ(LLVMGetOperand(ir_inst, 0), ir_slot);
										EXPECT_EQ(LLVMGetGEPSourceElementType(ir_inst), ty_array);
										ASSERT_EQ(LLVMGetNumOperands(ir_inst), 3);
										EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(ir_inst, 2))), u_bits);
										const LLVMUseRef use_element = LLVMGetFirstUse(ir_inst);
										ASSERT_NE(use_element, nullptr);
										ASSERT_EQ(LLVMGetNextUse(use_element), nullptr);
										const LLVMValueRef ir_access = LLVMGetUser(use_element);
										if (LLVMGetInstructionOpcode(ir_access) == LLVMStore) {
												EXPECT_EQ(LLVMGetOperand(ir_access, 0), LLVMGetParam(fn_replace, 1));
												EXPECT_EQ(LLVMGetOperand(ir_access, 1), ir_inst);
												++u_writes;
										} else {
												ASSERT_EQ(LLVMGetInstructionOpcode(ir_access), LLVMLoad);
												EXPECT_EQ(LLVMTypeOf(ir_access), LLVMGetElementType(ty_array));
												++u_reads;
										}
								}
						}
						EXPECT_EQ(u_reads, 1u);
						EXPECT_EQ(u_writes, 1u);
				}
		}

		TEST (BackendLowering, GrowableArrayRuntimeReceivesCheckedStrideAndTargetSizedCounts) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						for (const char *s_declaration :
						     { "int<65>[] values = [7];", "bool[] values = [false];", "char[] values = ['A'];", "float<16>[] values = [7.0];",
						       "float<32>[] values = [7.0];", "float<64>[] values = [7.0];", "int<65>?[] values = [null];", "bool?[] values = [false];",
						       "char?[] values = [null];", "float<16>?[] values = [null];", "float<64>?[] values = [null];", "range<int<12>>?[] values = [null];" }) {
								SCOPED_TRACE(s_declaration);
								const cloth::CheckedProgram cp_program = checkProgram(std::string("fn<int> main() { ") + s_declaration + R"(
    values.reserve(3);
    values.append(values[0]);
    values.insert(1, values.removeAt(0));
    values.clear();
    return 42;
})",
								                                                      { .sizeBits = u_bits });
								ASSERT_EQ(cp_program.localTypes.size(), 1u);
								const auto opt_cell = cp_program.storageLayout(cp_program.localTypes.begin()->second.element());
								if (!opt_cell) {
										ADD_FAILURE() << "Expected a checked storage layout for the array element";
										continue;
								}
								const backend::LoweredModule lm_module(cp_program);
								ASSERT_NO_THROW(lm_module.verify());
								const LLVMTypeRef                  ty_word   = LLVMIntTypeInContext(LLVMGetModuleContext(lm_module.get()), u_bits);
								const std::pair<const char *, int> v_calls[] = { { "cloth_rt_array_assign", 2 },
										                                             { "cloth_rt_array_reserve", 1 },
										                                             { "cloth_rt_array_append", -1 },
										                                             { "cloth_rt_array_insert", 1 },
										                                             { "cloth_rt_array_remove_at", 1 } };
								for (const auto &[s_name, i_wordOperand] : v_calls) {
										SCOPED_TRACE(s_name);
										const LLVMValueRef fn_runtime = LLVMGetNamedFunction(lm_module.get(), s_name);
										ASSERT_NE(fn_runtime, nullptr);
										LLVMUseRef use_call = LLVMGetFirstUse(fn_runtime);
										ASSERT_NE(use_call, nullptr);
										for (; use_call; use_call = LLVMGetNextUse(use_call)) {
												const LLVMValueRef ir_call = LLVMGetUser(use_call);
												ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
												const unsigned u_count = LLVMGetNumArgOperands(ir_call);
												ASSERT_GE(u_count, 4u);
												const LLVMValueRef ir_stride    = LLVMGetOperand(ir_call, u_count - 2);
												const LLVMValueRef ir_alignment = LLVMGetOperand(ir_call, u_count - 1);
												EXPECT_EQ(LLVMTypeOf(ir_stride), ty_word);
												EXPECT_EQ(LLVMTypeOf(ir_alignment), ty_word);
												ASSERT_NE(LLVMIsAConstantInt(ir_stride), nullptr);
												ASSERT_NE(LLVMIsAConstantInt(ir_alignment), nullptr);
												EXPECT_EQ(LLVMConstIntGetZExtValue(ir_stride), opt_cell->size);
												EXPECT_EQ(LLVMConstIntGetZExtValue(ir_alignment), opt_cell->alignment);
												if (i_wordOperand >= 0) {
														EXPECT_EQ(LLVMTypeOf(LLVMGetOperand(ir_call, static_cast<unsigned>(i_wordOperand))), ty_word);
												}
										}
								}
						}
				}
		}

		TEST (BackendLowering, RectangularArrayReadsUseInlineRowsAndCheckEachIndex) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program = checkProgram(R"(fn<int> main() = at(1, 2);
fn<int> at(final usize row, final usize col) {
    int<12>[2][3] rows := [[1, 2, 3], [4, 5, 42]];
    return rows[row][col] -> int;
})",
						                                                      { .sizeBits = u_bits });
						const auto                  it_rows    = std::ranges::find_if(cp_program.localTypes, [] (const auto &local) { return local.second.array(); });
						ASSERT_NE(it_rows, cp_program.localTypes.end());
						const cloth::ResolvedType &rt_rows = it_rows->second;
						EXPECT_EQ(cp_program.arrayDataLayout(rt_rows, 1), (cloth::StorageLayout{ .size = 6, .alignment = 2 }));
						EXPECT_EQ(cp_program.arrayDataLayout(rt_rows, 2), (cloth::StorageLayout{ .size = 12, .alignment = 2 }));
						EXPECT_FALSE(cp_program.arrayDataLayout(rt_rows, cp_program.layout.maximumSize() / 6 + 1));

						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_at = LLVMGetNamedFunction(lm_module.get(), "cloth.at");
						ASSERT_NE(fn_at, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_at));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_rows = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_rows), LLVMArrayTypeKind);
						EXPECT_EQ(LLVMGetArrayLength2(ty_rows), 2u);
						const LLVMTypeRef ty_row = LLVMGetElementType(ty_rows);
						ASSERT_EQ(LLVMGetTypeKind(ty_row), LLVMArrayTypeKind);
						EXPECT_EQ(LLVMGetArrayLength2(ty_row), 3u);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMGetElementType(ty_row)), 12u);
						const LLVMTargetDataRef td_target = LLVMGetModuleDataLayout(lm_module.get());
						EXPECT_EQ(LLVMABISizeOfType(td_target, ty_rows), 12u);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_rows), 2u);

						unsigned u_loads = 0;
						for (LLVMBasicBlockRef bb_block = LLVMGetFirstBasicBlock(fn_at); bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
								for (LLVMValueRef ir_inst = LLVMGetFirstInstruction(bb_block); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
										if (LLVMGetInstructionOpcode(ir_inst) != LLVMLoad) continue;
										EXPECT_EQ(LLVMTypeOf(ir_inst), LLVMGetElementType(ty_row));
										++u_loads;
								}
						}
						EXPECT_EQ(u_loads, 1u);
				}
		}

		TEST (BackendLowering, RectangularArrayStoresAddressTheCellInTheMutableLocal) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = put(1, 2, 7);
fn<int> put(final usize row, final usize col, final int<12> value) {
    int<12>[2][3] rows = [[1, 2, 3], [4, 5, 42]];
    rows[row][col] = value;
    return rows[1][2] -> int;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_put = LLVMGetNamedFunction(lm_module.get(), "cloth.put");
						ASSERT_NE(fn_put, nullptr);
						const LLVMUseRef use_value = LLVMGetFirstUse(LLVMGetParam(fn_put, 2));
						ASSERT_NE(use_value, nullptr);
						ASSERT_EQ(LLVMGetNextUse(use_value), nullptr);
						const LLVMValueRef ir_store = LLVMGetUser(use_value);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_store), LLVMStore);
						const LLVMValueRef ir_cell = LLVMGetOperand(ir_store, 1);
						ASSERT_NE(LLVMIsAGetElementPtrInst(ir_cell), nullptr);
						EXPECT_EQ(LLVMGetOperand(ir_cell, 2), LLVMGetParam(fn_put, 1));
						const LLVMValueRef ir_row = LLVMGetOperand(ir_cell, 0);
						ASSERT_NE(LLVMIsAGetElementPtrInst(ir_row), nullptr);
						EXPECT_EQ(LLVMGetOperand(ir_row, 2), LLVMGetParam(fn_put, 0));
						EXPECT_EQ(LLVMGetOperand(ir_row, 0), LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_put)));
						EXPECT_EQ(LLVMGetElementType(LLVMGetGEPSourceElementType(ir_row)), LLVMGetGEPSourceElementType(ir_cell));
				}
		}

		TEST (BackendLowering, RectangularArrayIterationCopiesEachRowIntoAnEntrySlot) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() {
    int<65>[2][3] rows := [[1, 2, 20], [3, 4, 22]];
    for (def row <- rows) row[2] = 0;
    return 42;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_main);
						const LLVMTypeRef       ty_row   = LLVMArrayType2(LLVMIntTypeInContext(LLVMGetModuleContext(lm_module.get()), 65), 3);
						unsigned                u_copies = 0;
						for (LLVMBasicBlockRef bb_block = LLVMGetNextBasicBlock(bb_entry); bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
								for (LLVMValueRef ir_inst = LLVMGetFirstInstruction(bb_block); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
										if (!LLVMIsAStoreInst(ir_inst)) continue;
										const LLVMValueRef ir_row = LLVMGetOperand(ir_inst, 0);
										if (LLVMTypeOf(ir_row) != ty_row) continue;
										++u_copies;
										const LLVMValueRef ir_binding = LLVMGetOperand(ir_inst, 1);
										ASSERT_NE(LLVMIsAAllocaInst(ir_binding), nullptr);
										EXPECT_EQ(LLVMGetInstructionParent(ir_binding), bb_entry);
										EXPECT_EQ(LLVMGetAllocatedType(ir_binding), ty_row);
										ASSERT_NE(LLVMIsALoadInst(ir_row), nullptr);
										const LLVMValueRef ir_address = LLVMGetOperand(ir_row, 0);
										ASSERT_NE(LLVMIsAGetElementPtrInst(ir_address), nullptr);
										EXPECT_EQ(LLVMGetGEPSourceElementType(ir_address), LLVMArrayType2(ty_row, 2));
										ASSERT_EQ(LLVMGetNumOperands(ir_address), 3);
										EXPECT_NE(LLVMGetOperand(ir_address, 0), ir_binding);
										const LLVMValueRef ir_index = LLVMGetOperand(ir_address, 2);
										ASSERT_NE(LLVMIsAPHINode(ir_index), nullptr);
										EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_index)), u_bits);
								}
						}
						EXPECT_EQ(u_copies, 1u);
				}
		}

		TEST (BackendLowering, CompoundArrayUpdateLoadsAndStoresThroughTheSameAddress) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = change(1);
fn<int> change(final usize index) { int<65>[2] values = [7, 40]; values[index] += delta(); return 42; }
fn<int<65>> delta() = 2;)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_delta = LLVMGetNamedFunction(lm_module.get(), "cloth.delta");
						ASSERT_NE(fn_delta, nullptr);
						const LLVMUseRef use_delta = LLVMGetFirstUse(fn_delta);
						ASSERT_NE(use_delta, nullptr);
						ASSERT_EQ(LLVMGetNextUse(use_delta), nullptr);
						const LLVMValueRef ir_rhs = LLVMGetUser(use_delta);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_rhs), LLVMCall);
						const LLVMValueRef ir_read = LLVMGetPreviousInstruction(ir_rhs);
						ASSERT_NE(ir_read, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_read), LLVMLoad);
						const LLVMValueRef ir_address = LLVMGetOperand(ir_read, 0);
						ASSERT_NE(LLVMIsAGetElementPtrInst(ir_address), nullptr);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(ir_address, 2))), u_bits);
						const LLVMValueRef ir_sum = LLVMGetNextInstruction(ir_rhs);
						ASSERT_NE(ir_sum, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_sum), LLVMAdd);
						EXPECT_EQ(LLVMGetOperand(ir_sum, 0), ir_read);
						EXPECT_EQ(LLVMGetOperand(ir_sum, 1), ir_rhs);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_sum)), 65u);
						EXPECT_FALSE(LLVMGetNUW(ir_sum));
						EXPECT_FALSE(LLVMGetNSW(ir_sum));
						const LLVMValueRef ir_write = LLVMGetNextInstruction(ir_sum);
						ASSERT_NE(ir_write, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_write), LLVMStore);
						EXPECT_EQ(LLVMGetOperand(ir_write, 0), ir_sum);
						EXPECT_EQ(LLVMGetOperand(ir_write, 1), ir_address);
				}
		}

		TEST (BackendLowering, FixedIntegerArrayEqualityLoopsOverFullWidthElements) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = if (same(7)) 42 else 1;
fn<bool> same(final int<65> n) { int<65>[5] a = [n, 1, 2, 3, 4]; int<65>[5] b = [7, 1, 2, 3, 4]; return a == b; })",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_same = LLVMGetNamedFunction(lm_module.get(), "cloth.same");
						ASSERT_NE(fn_same, nullptr);
						unsigned u_slots       = 0;
						unsigned u_comparisons = 0;
						for (LLVMBasicBlockRef bb_block = LLVMGetFirstBasicBlock(fn_same); bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
								for (LLVMValueRef ir_inst = LLVMGetFirstInstruction(bb_block); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
										if (LLVMIsAAllocaInst(ir_inst)) ++u_slots;
										if (!LLVMIsAICmpInst(ir_inst) || !LLVMIsALoadInst(LLVMGetOperand(ir_inst, 0))) continue;
										++u_comparisons;
										EXPECT_EQ(LLVMGetICmpPredicate(ir_inst), LLVMIntEQ);
										LLVMValueRef ir_offset = nullptr;
										for (const unsigned u_side : { 0u, 1u }) {
												const LLVMValueRef ir_load = LLVMGetOperand(ir_inst, u_side);
												ASSERT_NE(LLVMIsALoadInst(ir_load), nullptr);
												ASSERT_EQ(LLVMGetTypeKind(LLVMTypeOf(ir_load)), LLVMIntegerTypeKind);
												EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_load)), 65u);
												const LLVMValueRef ir_address = LLVMGetOperand(ir_load, 0);
												ASSERT_NE(LLVMIsAGetElementPtrInst(ir_address), nullptr);
												ASSERT_EQ(LLVMGetNumOperands(ir_address), 3);
												const LLVMValueRef ir_index = LLVMGetOperand(ir_address, 2);
												ASSERT_NE(LLVMIsAPHINode(ir_index), nullptr);
												EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_index)), u_bits);
												if (ir_offset) {
														EXPECT_EQ(ir_index, ir_offset);
												}
												ir_offset = ir_index;
										}
								}
						}
						EXPECT_EQ(u_slots, 2u);
						EXPECT_EQ(u_comparisons, 1u);
				}
		}

		TEST (BackendLowering, GrowableArrayTraversalGuardsFullWidthCellLoadsOnBothTargets) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() {
    int<65>[] values = [7, 42];
    int<65>[] saved := values;
    if (values != saved) return 1;
    for (def cell <- values) { values.clear(); if (cell == 42) return 42; }
    return 2;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						unsigned u_traversals = 0;
						for (LLVMBasicBlockRef bb_block = LLVMGetFirstBasicBlock(fn_main); bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
								const std::string_view sv_name = LLVMGetBasicBlockName(bb_block);
								if (sv_name != "array.equal.element" && sv_name != "for.body") continue;
								SCOPED_TRACE(sv_name);
								++u_traversals;
								const LLVMValueRef ir_index = LLVMGetFirstInstruction(bb_block);
								ASSERT_NE(LLVMIsAPHINode(ir_index), nullptr);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_index)), u_bits);
								const LLVMValueRef ir_entry = LLVMGetBasicBlockTerminator(LLVMGetIncomingBlock(ir_index, 0));
								ASSERT_TRUE(LLVMIsConditional(ir_entry));
								EXPECT_EQ(LLVMGetSuccessor(ir_entry, 0), bb_block);
								EXPECT_NE(LLVMGetSuccessor(ir_entry, 1), bb_block);
								unsigned u_reads = 0;
								for (LLVMValueRef ir = LLVMGetFirstInstruction(bb_block); ir; ir = LLVMGetNextInstruction(ir)) {
										if (!LLVMIsALoadInst(ir)) continue;
										const LLVMValueRef ir_address = LLVMGetOperand(ir, 0);
										if (!LLVMIsAGetElementPtrInst(ir_address)) continue;
										EXPECT_EQ(LLVMGetOperand(ir_address, LLVMGetNumOperands(ir_address) - 1), ir_index);
										EXPECT_EQ(LLVMTypeOf(ir), LLVMIntTypeInContext(LLVMGetModuleContext(lm_module.get()), 65));
										++u_reads;
								}
								EXPECT_EQ(u_reads, sv_name == "for.body" ? 1u : 2u);
						}
						EXPECT_EQ(u_traversals, 2u);
				}
		}

		TEST (BackendLowering, NullableFixedArrayEqualityGuardsCellLoadsWithBothPresenceFlags) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = if (same(true, false)) 1 else 42;
fn<bool> same(final bool a, final bool b) {
    int<65>[2]? left := if (a) [0, 1] else null;
    int<65>[2]? right := if (b) [0, 1] else null;
    return left == right;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_same = LLVMGetNamedFunction(lm_module.get(), "cloth.same");
						ASSERT_NE(fn_same, nullptr);
						const LLVMBasicBlockRef bb_end    = LLVMGetLastBasicBlock(fn_same);
						const LLVMValueRef      ir_result = LLVMGetFirstInstruction(bb_end);
						ASSERT_NE(LLVMIsAPHINode(ir_result), nullptr);
						ASSERT_EQ(LLVMCountIncoming(ir_result), 2u);
						const LLVMBasicBlockRef bb_start  = LLVMGetIncomingBlock(ir_result, 0);
						const LLVMBasicBlockRef bb_cells  = LLVMGetIncomingBlock(ir_result, 1);
						const LLVMValueRef      ir_branch = LLVMGetBasicBlockTerminator(bb_start);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						EXPECT_EQ(LLVMGetSuccessor(ir_branch, 0), bb_cells);
						EXPECT_EQ(LLVMGetSuccessor(ir_branch, 1), bb_end);
						const LLVMValueRef ir_both = LLVMGetCondition(ir_branch);
						const LLVMValueRef ir_same = LLVMGetIncomingValue(ir_result, 0);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_both), LLVMAnd);
						ASSERT_NE(LLVMIsAICmpInst(ir_same), nullptr);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_same), LLVMIntEQ);
						const LLVMValueRef ir_equal = LLVMGetIncomingValue(ir_result, 1);
						ASSERT_NE(LLVMIsAICmpInst(ir_equal), nullptr);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_equal), LLVMIntEQ);
						for (const unsigned u_side : { 0u, 1u }) {
								EXPECT_EQ(LLVMGetOperand(ir_both, u_side), LLVMGetOperand(ir_same, u_side));
								const LLVMValueRef ir_cell = LLVMGetOperand(ir_equal, u_side);
								ASSERT_NE(LLVMIsALoadInst(ir_cell), nullptr);
								EXPECT_EQ(LLVMGetInstructionParent(ir_cell), bb_cells);
								EXPECT_EQ(LLVMTypeOf(ir_cell), LLVMIntTypeInContext(LLVMGetModuleContext(lm_module.get()), 65));
						}
				}
		}

		TEST (BackendLowering, RectangularArrayEqualityFoldsDifferentShapesAndEmptyBuffers) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = if (!differentShapes(7) && emptyRows()) 42 else 1;
fn<bool> differentShapes(final int n) {
    int[1][2][1] a := [[[n], [0]]];
    int[1][1][2] b := [[[n, 0]]];
    return a == b;
}
fn<bool> emptyRows() { int[2][0] a := [[], []]; return a == a; })",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						for (const auto &[s_name, b_expected] : { std::pair{ "cloth.differentShapes", false }, std::pair{ "cloth.emptyRows", true } }) {
								SCOPED_TRACE(s_name);
								const LLVMValueRef fn_compare = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_compare, nullptr);
								ASSERT_EQ(LLVMCountBasicBlocks(fn_compare), 1u);
								const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_compare));
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
								const LLVMValueRef ir_result = LLVMGetOperand(ir_return, 0);
								ASSERT_NE(LLVMIsAConstantInt(ir_result), nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(ir_result), b_expected);
						}
				}
		}

		TEST (BackendLowering, FixedFloatArrayInequalityUsesOrderedElementEquality) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						for (const unsigned u_width : { 16u, 32u, 64u }) {
								SCOPED_TRACE(u_width);
								const std::string            s_type = "float<" + std::to_string(u_width) + ">";
								const backend::LoweredModule lm_module(checkProgram("fn<int> main() = if (different(0.0)) 1 else 42;\nfn<bool> different(final " + s_type +
								                                                        " value) { " + s_type + "[1] a := [value]; return a != a; }",
								                                                    { .sizeBits = u_bits }));
								ASSERT_NO_THROW(lm_module.verify());
								const LLVMValueRef fn_different = LLVMGetNamedFunction(lm_module.get(), "cloth.different");
								ASSERT_NE(fn_different, nullptr);
								unsigned u_comparisons = 0;
								for (LLVMBasicBlockRef bb_block = LLVMGetFirstBasicBlock(fn_different); bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
										for (LLVMValueRef ir_inst = LLVMGetFirstInstruction(bb_block); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
												if (!LLVMIsAFCmpInst(ir_inst)) continue;
												++u_comparisons;
												EXPECT_EQ(LLVMGetFCmpPredicate(ir_inst), LLVMRealOEQ);
												for (const unsigned u_side : { 0u, 1u }) {
														const LLVMValueRef ir_operand = LLVMGetOperand(ir_inst, u_side);
														EXPECT_EQ(LLVMGetTypeKind(LLVMTypeOf(ir_operand)), u_width == 64 ? LLVMDoubleTypeKind : LLVMFloatTypeKind);
														if (u_width == 16) {
																ASSERT_NE(LLVMIsACallInst(ir_operand), nullptr);
																EXPECT_EQ(LLVMGetCalledValue(ir_operand), LLVMGetNamedFunction(lm_module.get(), "cloth.fp16.extend"));
														}
												}
										}
								}
								EXPECT_EQ(u_comparisons, 1u);
						}
				}
		}

		TEST (BackendLowering, AbsentRangeElementsIgnoreTheUnusedEndpointsAndInclusionFlag) {
				const std::unique_ptr<LLVMOpaqueContext, decltype(&LLVMContextDispose)> ctx_context(LLVMContextCreate(), LLVMContextDispose);
				const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> ir_builder(LLVMCreateBuilderInContext(ctx_context.get()), LLVMDisposeBuilder);
				const LLVMTypeRef  ty_range  = backend::detail::RangeValue::type(LLVMIntTypeInContext(ctx_context.get(), 65));
				const LLVMTypeRef  ty_bool   = LLVMInt1TypeInContext(ctx_context.get());
				const LLVMValueRef ir_absent = LLVMConstNull(backend::detail::nullable::type(ty_range));
				const LLVMValueRef ir_absentPoison =
				    backend::detail::nullable::pack(ir_builder.get(), LLVMGetPoison(ty_range), LLVMConstNull(LLVMInt8TypeInContext(ctx_context.get())));
				const LLVMValueRef ir_presentEmpty = backend::detail::nullable::presentConstant(LLVMConstNull(ty_range));
				EXPECT_EQ(backend::detail::RangeValue::equalPackedIntegers(ir_builder.get(), ir_absentPoison, ir_absent, true), LLVMConstAllOnes(ty_bool));
				EXPECT_EQ(backend::detail::RangeValue::equalPackedIntegers(ir_builder.get(), ir_absentPoison, ir_presentEmpty, true), LLVMConstNull(ty_bool));
				EXPECT_EQ(backend::detail::RangeValue::equalPackedIntegers(ir_builder.get(), ir_presentEmpty, ir_absentPoison, true), LLVMConstNull(ty_bool));
		}

		TEST (BackendLowering, FixedArrayLayoutMatchesEverySupportedIntegerWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program = checkProgram(
						    "fn<int> main() { int[3] signedValues := [0, 0, 0]; unsigned int[3] unsignedValues := [0, 0, 0]; return 42; }", { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						backend::detail::ValueTypes  vt_types(lm_module.get(), cp_program);
						const LLVMTargetDataRef      td_target = LLVMGetModuleDataLayout(lm_module.get());
						ASSERT_EQ(cp_program.localTypes.size(), 2u);
						for (const decltype(cp_program.localTypes)::value_type &entry : cp_program.localTypes) {
								cloth::ResolvedType rt_array = entry.second;
								SCOPED_TRACE(rt_array.spelling());
								for (unsigned u_width = 1; u_width <= cloth::MAX_INTEGER_BITS; ++u_width) {
										rt_array.width             = u_width;
										const LLVMTypeRef ty_array = vt_types.localType(rt_array);
										ASSERT_NE(ty_array, nullptr) << u_width;
										ASSERT_EQ(LLVMGetArrayLength2(ty_array), 3u) << u_width;
										const LLVMTypeRef          ty_element = LLVMGetElementType(ty_array);
										const cloth::StorageLayout sl_element = cp_program.layout.integerStorage(u_width);
										ASSERT_EQ(LLVMGetIntTypeWidth(ty_element), u_width) << u_width;
										ASSERT_EQ(LLVMABISizeOfType(td_target, ty_element), sl_element.size) << u_width;
										ASSERT_EQ(LLVMABISizeOfType(td_target, ty_array), 3 * sl_element.size) << u_width;
										ASSERT_EQ(LLVMABIAlignmentOfType(td_target, ty_array), sl_element.alignment) << u_width;
								}
						}
				}
		}

}
