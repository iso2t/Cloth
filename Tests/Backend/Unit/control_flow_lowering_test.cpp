// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>

#include <algorithm>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

#include <ast/stmt/loop_control.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>

namespace {

		using backend::test::checkProgram;
		using backend::test::nativeTargetWidths;

		TEST (BackendLowering, BranchesOnceAndReturnsFromTheSelectedArmOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = choose(true);
fn<int> choose(final bool flag) { if (probe(flag)) { return 42; } else { return 7; } }
fn<bool> probe(final bool flag) = flag;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_choose = LLVMGetNamedFunction(lm_module.get(), "cloth.choose");
						ASSERT_NE(fn_choose, nullptr);
						ASSERT_EQ(LLVMCountBasicBlocks(fn_choose), 3u);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_choose);
						const LLVMValueRef      ir_call  = LLVMGetFirstInstruction(bb_entry);
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_call), LLVMGetNamedFunction(lm_module.get(), "cloth.probe"));
						EXPECT_EQ(LLVMGetOperand(ir_call, 0), LLVMGetParam(fn_choose, 0));
						const LLVMValueRef ir_test = LLVMGetNextInstruction(ir_call);
						ASSERT_NE(ir_test, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_test), LLVMICmp);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_test), LLVMIntNE);
						EXPECT_EQ(LLVMGetOperand(ir_test, 0), ir_call);
						EXPECT_TRUE(LLVMIsNull(LLVMGetOperand(ir_test, 1)));
						const LLVMValueRef ir_branch = LLVMGetBasicBlockTerminator(bb_entry);
						ASSERT_EQ(LLVMGetNextInstruction(ir_test), ir_branch);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						EXPECT_EQ(LLVMGetCondition(ir_branch), ir_test);

						const unsigned u_results[] = { 42, 7 };
						for (unsigned u_arm = 0; u_arm < 2; ++u_arm) {
								const LLVMBasicBlockRef bb_arm    = LLVMGetSuccessor(ir_branch, u_arm);
								const LLVMValueRef      ir_return = LLVMGetBasicBlockTerminator(bb_arm);
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
								ASSERT_EQ(LLVMGetNumOperands(ir_return), 1);
								const LLVMValueRef ir_value = LLVMGetOperand(ir_return, 0);
								ASSERT_NE(LLVMIsAConstantInt(ir_value), nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(ir_value), u_results[u_arm]);
						}
				}
		}

		TEST (BackendLowering, JoinsBothConditionalValuesAtTheReturnOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = choose(true);
fn<int> choose(final bool flag) { return if (flag) 42 else 7; }
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_choose = LLVMGetNamedFunction(lm_module.get(), "cloth.choose");
						ASSERT_NE(fn_choose, nullptr);
						const LLVMValueRef ir_branch = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_choose));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						const LLVMBasicBlockRef bb_then = LLVMGetSuccessor(ir_branch, 0);
						const LLVMBasicBlockRef bb_else = LLVMGetSuccessor(ir_branch, 1);
						const LLVMValueRef      ir_then = LLVMGetBasicBlockTerminator(bb_then);
						const LLVMValueRef      ir_else = LLVMGetBasicBlockTerminator(bb_else);
						ASSERT_EQ(LLVMGetNumSuccessors(ir_then), 1u);
						ASSERT_EQ(LLVMGetNumSuccessors(ir_else), 1u);
						const LLVMBasicBlockRef bb_join = LLVMGetSuccessor(ir_then, 0);
						EXPECT_EQ(LLVMGetSuccessor(ir_else, 0), bb_join);
						const LLVMValueRef ir_phi = LLVMGetFirstInstruction(bb_join);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_phi), LLVMPHI);
						ASSERT_EQ(LLVMCountIncoming(ir_phi), 2u);
						for (unsigned i = 0; i < LLVMCountIncoming(ir_phi); ++i) {
								const LLVMBasicBlockRef bb_source = LLVMGetIncomingBlock(ir_phi, i);
								ASSERT_TRUE(bb_source == bb_then || bb_source == bb_else);
								const LLVMValueRef ir_value = LLVMGetIncomingValue(ir_phi, i);
								ASSERT_NE(LLVMIsAConstantInt(ir_value), nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(ir_value), bb_source == bb_then ? 42u : 7u);
						}
						const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(bb_join);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_return, 0), ir_phi);
				}
		}

		TEST (BackendLowering, JoinsOnlyTheContinuingPredecessorAfterAGuardedDivision) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = offset(false, 84, 2) -> int;
fn<int<12>> offset(final bool flag, final int<12> n, final int<12> divisor) {
    int<12> selected := if (flag) { return n; } else n / divisor;
    return selected + 1;
}
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_offset = LLVMGetNamedFunction(lm_module.get(), "cloth.offset");
						ASSERT_NE(fn_offset, nullptr);
						const LLVMValueRef ir_branch = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_offset));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						const LLVMValueRef ir_early = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 0));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_early), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_early, 0), LLVMGetParam(fn_offset, 1));
						const LLVMValueRef ir_guard = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 1));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_guard), 2u);
						const LLVMValueRef ir_overflow = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_guard, 1));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_overflow), 2u);
						const LLVMBasicBlockRef bb_valid = LLVMGetSuccessor(ir_overflow, 1);
						const LLVMValueRef      ir_exit  = LLVMGetBasicBlockTerminator(bb_valid);
						ASSERT_EQ(LLVMGetNumSuccessors(ir_exit), 1u);
						const LLVMValueRef ir_phi = LLVMGetFirstInstruction(LLVMGetSuccessor(ir_exit, 0));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_phi), LLVMPHI);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_phi)), 12u);
						ASSERT_EQ(LLVMCountIncoming(ir_phi), 1u);
						EXPECT_EQ(LLVMGetIncomingBlock(ir_phi, 0), bb_valid);
						EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetIncomingValue(ir_phi, 0)), LLVMSDiv);
				}
		}

		TEST (BackendLowering, SkipsTheCallWhenItsConditionalArgumentAlwaysReturns) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = unused(if (true) { return 42; } else 7);
fn<int> unused(int n) = n;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth.unused"), nullptr);
						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMValueRef ir_branch = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 0))), LLVMRet);
						EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 1))), LLVMUnreachable);
				}
		}

		TEST (BackendLowering, RechecksTheWhileConditionAndReusesLoopLocalStorage) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = sum(3);
fn<int> sum(int remaining) {
    int total = 0;
    while (more(remaining)) {
        int term = remaining;
        total += term;
        remaining--;
    }
    return total;
}
fn<bool> more(final int n) = n > 0;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_sum = LLVMGetNamedFunction(lm_module.get(), "cloth.sum");
						ASSERT_NE(fn_sum, nullptr);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_sum);
						const LLVMValueRef      ir_start = LLVMGetBasicBlockTerminator(bb_entry);
						ASSERT_EQ(LLVMGetNumSuccessors(ir_start), 1u);
						const LLVMBasicBlockRef bb_test   = LLVMGetSuccessor(ir_start, 0);
						const LLVMValueRef      ir_branch = LLVMGetBasicBlockTerminator(bb_test);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						const LLVMValueRef ir_predicate = LLVMGetCondition(ir_branch);
						ASSERT_NE(LLVMIsAICmpInst(ir_predicate), nullptr);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_predicate), LLVMIntNE);
						const LLVMValueRef ir_call = LLVMGetOperand(ir_predicate, 0);
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_call), LLVMGetNamedFunction(lm_module.get(), "cloth.more"));
						EXPECT_EQ(LLVMGetInstructionParent(ir_call), bb_test);
						const LLVMValueRef ir_back = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 0));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_back), 1u);
						EXPECT_EQ(LLVMGetSuccessor(ir_back, 0), bb_test);
						EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 1))), LLVMRet);

						unsigned u_slots = 0;
						for (LLVMBasicBlockRef bb = bb_entry; bb; bb = LLVMGetNextBasicBlock(bb)) {
								for (LLVMValueRef ir = LLVMGetFirstInstruction(bb); ir; ir = LLVMGetNextInstruction(ir)) {
										if (LLVMIsAAllocaInst(ir)) {
												EXPECT_EQ(bb, bb_entry);
												++u_slots;
										}
								}
						}
						EXPECT_EQ(u_slots, 3u);
				}
		}

		TEST (BackendLowering, TraversesReadOnlyFixedArraysWithATargetSizedIndex) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() {
    for (int unused <- []) skipped();
    int[2] digits := [4, 2];
    int result = 0;
    for (def digit <- digits) result = result * 10 + digit;
    return result;
}
fn<void> skipped() {})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth.skipped"), nullptr);
						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_main);
						unsigned                u_arrays = 0, u_indexedReads = 0;
						for (LLVMBasicBlockRef bb_block = bb_entry; bb_block; bb_block = LLVMGetNextBasicBlock(bb_block)) {
								for (LLVMValueRef ir_inst = LLVMGetFirstInstruction(bb_block); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
										if (LLVMIsAAllocaInst(ir_inst)) {
												EXPECT_EQ(bb_block, bb_entry);
												if (LLVMGetTypeKind(LLVMGetAllocatedType(ir_inst)) == LLVMArrayTypeKind) ++u_arrays;
										}
										if (!LLVMIsAGetElementPtrInst(ir_inst)) continue;
										++u_indexedReads;
										ASSERT_EQ(LLVMGetNumOperands(ir_inst), 3);
										const LLVMValueRef ir_index = LLVMGetOperand(ir_inst, 2);
										ASSERT_NE(LLVMIsAPHINode(ir_index), nullptr);
										EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_index)), u_bits);
										EXPECT_EQ(LLVMCountIncoming(ir_index), 2u);
								}
						}
						EXPECT_EQ(u_arrays, 1u);
						EXPECT_EQ(u_indexedReads, 1u);
				}
		}

		TEST (BackendLowering, IntegerRangesCompareAndAdvanceAtTheCheckedWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(
						    checkProgram(R"(fn<int> main() = signedRange(-1, 1) + unsignedRange(0, 1) + signedInclusive(-1, 1) + unsignedInclusive(0, 1);
fn<int> signedRange(final int<65> first, final int<65> last) { for (def n <- first..last) n = last; return 0; }
fn<int> unsignedRange(final usize first, final usize last) { for (def n <- first..last) n = last; return 0; }
fn<int> signedInclusive(final int<65> first, final int<65> last) { for (def n <- first..=last) n = last; return 0; }
fn<int> unsignedInclusive(final usize first, final usize last) { for (def n <- first..=last) n = last; return 0; })",
						                 { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						for (const auto &[s_name, predicate] : { std::pair{ "cloth.signedRange", LLVMIntSLT }, std::pair{ "cloth.unsignedRange", LLVMIntULT },
						                                         std::pair{ "cloth.signedInclusive", LLVMIntSLE }, std::pair{ "cloth.unsignedInclusive", LLVMIntULE } }) {
								SCOPED_TRACE(s_name);
								const unsigned     u_width  = predicate == LLVMIntSLT || predicate == LLVMIntSLE ? 65u : u_bits;
								const LLVMValueRef fn_range = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_range, nullptr);
								const LLVMBasicBlockRef bb_entry  = LLVMGetEntryBasicBlock(fn_range);
								const LLVMValueRef      ir_branch = LLVMGetBasicBlockTerminator(bb_entry);
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
								ASSERT_TRUE(LLVMIsConditional(ir_branch));
								const LLVMValueRef ir_test = LLVMGetCondition(ir_branch);
								ASSERT_NE(LLVMIsAICmpInst(ir_test), nullptr);
								EXPECT_EQ(LLVMGetICmpPredicate(ir_test), predicate);
								EXPECT_EQ(LLVMGetOperand(ir_test, 0), LLVMGetParam(fn_range, 0));
								EXPECT_EQ(LLVMGetOperand(ir_test, 1), LLVMGetParam(fn_range, 1));
								unsigned u_increments = 0;
								for (LLVMBasicBlockRef bb = bb_entry; bb; bb = LLVMGetNextBasicBlock(bb)) {
										for (LLVMValueRef ir = LLVMGetFirstInstruction(bb); ir; ir = LLVMGetNextInstruction(ir)) {
												if (LLVMGetInstructionOpcode(ir) != LLVMAdd) continue;
												++u_increments;
												EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir)), u_width);
												EXPECT_FALSE(LLVMGetNUW(ir));
												EXPECT_FALSE(LLVMGetNSW(ir));
										}
								}
								EXPECT_EQ(u_increments, 1u);
						}
				}
		}

		TEST (BackendLowering, PostfixRangeStepsUseTheCounterWidthAndAllowOverflowDetection) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() {
    for (int<65> n <- int<65>::min..=int<65>::max; n++) n = int<65>::max;
    for (usize n <- usize::min..=usize::max; n++) n = usize::max;
    for (int<65> n <- int<65>::max..=int<65>::min; n--) n = int<65>::min;
    for (usize n <- usize::max..=usize::min; n--) n = usize::min;
    return 0;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						for (const LLVMOpcode op_step : { LLVMAdd, LLVMSub }) {
								SCOPED_TRACE(op_step);
								std::vector<unsigned> v_widths;
								for (LLVMBasicBlockRef bb = LLVMGetEntryBasicBlock(fn_main); bb; bb = LLVMGetNextBasicBlock(bb)) {
										for (LLVMValueRef ir = LLVMGetFirstInstruction(bb); ir; ir = LLVMGetNextInstruction(ir)) {
												if (LLVMGetInstructionOpcode(ir) != op_step) continue;
												v_widths.push_back(LLVMGetIntTypeWidth(LLVMTypeOf(ir)));
												EXPECT_FALSE(LLVMGetNSW(ir));
												EXPECT_FALSE(LLVMGetNUW(ir));
										}
								}
								std::ranges::sort(v_widths);
								EXPECT_EQ(v_widths, (std::vector<unsigned>{ u_bits, 65u }));
						}
				}
		}

		TEST (BackendLowering, RangeAdditionAndSubtractionCheckOverflowAtTheCounterWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = walk(-2, 2);
fn<int> walk(final int<65> signedStep, final usize unsignedStep) {
    for (int<65> n <- int<65>::max..=int<65>::min; n += signedStep) n = int<65>::min;
    for (usize n <- 0..=usize::max; n += unsignedStep) n = usize::max;
    for (int<65> n <- int<65>::min..=int<65>::max; n -= signedStep) n = int<65>::max;
    for (usize n <- usize::max..=0; n -= unsignedStep) n = 0;
    return 0;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const std::string s_unsignedAdd = "llvm.uadd.with.overflow.i" + std::to_string(u_bits);
						const std::string s_unsignedSub = "llvm.usub.with.overflow.i" + std::to_string(u_bits);
						for (const char *s_name : { "llvm.sadd.with.overflow.i65", s_unsignedAdd.c_str(), "llvm.ssub.with.overflow.i65", s_unsignedSub.c_str() }) {
								SCOPED_TRACE(s_name);
								const LLVMValueRef fn_update = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_update, nullptr);
								ASSERT_NE(LLVMGetFirstUse(fn_update), nullptr);
								EXPECT_NE(LLVMIsACallInst(LLVMGetUser(LLVMGetFirstUse(fn_update))), nullptr);
						}
				}
		}

		TEST (BackendLowering, RangeProductsUseCheckedNativeOrMultiwordMultiplication) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = walk(-2, 2, -1);
fn<int> walk(final isize signedFactor, final usize unsignedFactor, final int<129> wideFactor) {
    for (isize n <- isize::min..=isize::max; n *= signedFactor) n = isize::max;
    for (usize n <- 0..=usize::max; n *= unsignedFactor) n = usize::max;
    for (int<129> n <- int<129>::min..=int<129>::max; n *= wideFactor) n = int<129>::min;
    return 0;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const std::string s_signed   = "llvm.smul.with.overflow.i" + std::to_string(u_bits);
						const std::string s_unsigned = "llvm.umul.with.overflow.i" + std::to_string(u_bits);
						for (const char *s_name : { s_signed.c_str(), s_unsigned.c_str(), "cloth_rt_mul_words" }) {
								const LLVMValueRef fn_mul = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_mul, nullptr) << s_name;
								ASSERT_NE(LLVMGetFirstUse(fn_mul), nullptr) << s_name;
						}
						const LLVMValueRef fn_walk = LLVMGetNamedFunction(lm_module.get(), "cloth.walk");
						ASSERT_NE(fn_walk, nullptr);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_walk);
						for (LLVMBasicBlockRef bb = LLVMGetNextBasicBlock(bb_entry); bb; bb = LLVMGetNextBasicBlock(bb))
								for (LLVMValueRef ir = LLVMGetFirstInstruction(bb); ir; ir = LLVMGetNextInstruction(ir)) EXPECT_NE(LLVMGetInstructionOpcode(ir), LLVMAlloca);
				}
		}

		TEST (BackendLowering, RangeDivisionAndRemainderUseTheSignednessAndWidthOfTheCounter) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = walk(-2, 2, 2, 2);
fn<int> walk(final isize signedNative, final usize unsignedNative, final int<97> signedWide, final unsigned int<65> unsignedWide) {
    for (isize n <- 24..=6; n /= signedNative) {}
    for (usize n <- 24..=6; n /= unsignedNative) {}
    for (int<97> n <- 24..=6; n /= signedWide) {}
    for (unsigned int<65> n <- 24..=6; n /= unsignedWide) {}
    for (isize n <- 35..=7; n %= signedNative) {}
    for (usize n <- 35..=7; n %= unsignedNative) {}
    for (int<97> n <- 35..=7; n %= signedWide) {}
    for (unsigned int<65> n <- 35..=7; n %= unsignedWide) {}
    return 0;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_walk   = LLVMGetNamedFunction(lm_module.get(), "cloth.walk");
						const LLVMValueRef fn_divmod = LLVMGetNamedFunction(lm_module.get(), "cloth_rt_divmod_words");
						ASSERT_NE(fn_walk, nullptr);
						ASSERT_NE(fn_divmod, nullptr);
						const LLVMBasicBlockRef                    bb_entry = LLVMGetEntryBasicBlock(fn_walk);
						std::vector<LLVMOpcode>                    v_native;
						std::vector<std::pair<unsigned, unsigned>> v_wide;
						for (LLVMBasicBlockRef bb = bb_entry; bb; bb = LLVMGetNextBasicBlock(bb)) {
								for (LLVMValueRef ir = LLVMGetFirstInstruction(bb); ir; ir = LLVMGetNextInstruction(ir)) {
										const LLVMOpcode op = LLVMGetInstructionOpcode(ir);
										if (op == LLVMAlloca) {
												EXPECT_EQ(bb, bb_entry);
										}
										if (op == LLVMSDiv || op == LLVMUDiv || op == LLVMSRem || op == LLVMURem) {
												EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir)), u_bits);
												if (op == LLVMSDiv || op == LLVMUDiv) {
														EXPECT_FALSE(LLVMGetExact(ir));
												}
												v_native.push_back(op);
										}
										if (op == LLVMCall && LLVMGetCalledValue(ir) == fn_divmod) {
												v_wide.emplace_back(LLVMConstIntGetZExtValue(LLVMGetOperand(ir, 3)), LLVMConstIntGetZExtValue(LLVMGetOperand(ir, 4)));
										}
								}
						}
						for (const LLVMOpcode op : { LLVMSDiv, LLVMUDiv, LLVMSRem, LLVMURem }) EXPECT_EQ(std::ranges::count(v_native, op), 1);
						std::ranges::sort(v_wide);
						EXPECT_EQ(v_wide, (std::vector<std::pair<unsigned, unsigned>>{ { 3, 0 }, { 3, 0 }, { 4, 1 }, { 4, 1 } }));
				}
		}

		TEST (BackendLowering, RangeAssignmentUsesTheReplacementAsTheNextCounter) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() {
    for (isize n <- 0..=19; n = replacement()) { if (n == 19) break; }
    return 42;
}
fn<isize> replacement() = 19;)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_replacement = LLVMGetNamedFunction(lm_module.get(), "cloth.replacement");
						ASSERT_NE(fn_replacement, nullptr);
						const LLVMUseRef use_call = LLVMGetFirstUse(fn_replacement);
						ASSERT_NE(use_call, nullptr);
						EXPECT_EQ(LLVMGetNextUse(use_call), nullptr);
						const LLVMValueRef ir_call = LLVMGetUser(use_call);
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_call)), u_bits);
						bool b_feedsCounter = false;
						for (LLVMUseRef use = LLVMGetFirstUse(ir_call); use; use = LLVMGetNextUse(use)) {
								if (LLVMIsAPHINode(LLVMGetUser(use))) b_feedsCounter = true;
						}
						EXPECT_TRUE(b_feedsCounter);
				}
		}

		TEST (BackendLowering, LeavesEndlessLoopsWithoutAnImplicitReturn) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						for (const char *s_source : { "pub fn<int> main() { while (true) {} }", "pub fn<int> main() { do {} while (true); }" }) {
								SCOPED_TRACE(s_source);
								const backend::LoweredModule lm_module(checkProgram(s_source, { .sizeBits = u_bits }));
								ASSERT_NO_THROW(lm_module.verify());
								const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
								ASSERT_NE(fn_main, nullptr);
								for (LLVMBasicBlockRef bb = LLVMGetEntryBasicBlock(fn_main); bb; bb = LLVMGetNextBasicBlock(bb)) {
										const LLVMValueRef ir_exit = LLVMGetBasicBlockTerminator(bb);
										ASSERT_EQ(LLVMGetInstructionOpcode(ir_exit), LLVMBr);
										EXPECT_FALSE(LLVMIsConditional(ir_exit));
								}
						}
				}
		}

		TEST (BackendLowering, ReturnsFromAWhileConditionBeforeEnteringTheBody) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = answer(true);
fn<int> answer(final bool flag) {
    while (if (flag) { return 42; } else { return 7; }) { unused(); }
}
fn<void> unused() {}
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth.unused"), nullptr);
				}
		}

		TEST (BackendLowering, TestsTheDoWhileConditionAfterTheBody) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() {
    do { touch(); } while (again());
    return 42;
}
fn<void> touch() {}
fn<bool> again() = false;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMValueRef ir_start = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_start), 1u);
						const LLVMBasicBlockRef bb_body  = LLVMGetSuccessor(ir_start, 0);
						const LLVMValueRef      ir_touch = LLVMGetFirstInstruction(bb_body);
						ASSERT_NE(LLVMIsACallInst(ir_touch), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_touch), LLVMGetNamedFunction(lm_module.get(), "cloth.touch"));
						const LLVMValueRef ir_bodyExit = LLVMGetBasicBlockTerminator(bb_body);
						ASSERT_EQ(LLVMGetNumSuccessors(ir_bodyExit), 1u);
						const LLVMBasicBlockRef bb_test   = LLVMGetSuccessor(ir_bodyExit, 0);
						const LLVMValueRef      ir_branch = LLVMGetBasicBlockTerminator(bb_test);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						const LLVMValueRef ir_predicate = LLVMGetCondition(ir_branch);
						ASSERT_NE(LLVMIsAICmpInst(ir_predicate), nullptr);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_predicate), LLVMIntNE);
						const LLVMValueRef ir_again = LLVMGetOperand(ir_predicate, 0);
						ASSERT_NE(LLVMIsACallInst(ir_again), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_again), LLVMGetNamedFunction(lm_module.get(), "cloth.again"));
						EXPECT_EQ(LLVMGetInstructionParent(ir_again), bb_test);
						EXPECT_EQ(LLVMGetSuccessor(ir_branch, 0), bb_body);
						EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 1))), LLVMRet);
				}
		}

		TEST (BackendLowering, SkipsTheDoWhileConditionWhenTheBodyReturns) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(
						    checkProgram("pub fn<int> main() { do { return 42; } while (unused()); }\nfn<bool> unused() = true;", { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth.unused"), nullptr);
				}
		}

		TEST (BackendLowering, UsesTheCheckedLoopTargetForANestedContinue) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						cloth::CheckedProgram cp_program = checkProgram(R"(pub fn<int> main() = route(false, false);
fn<int> route(final bool outer, final bool inner) {
    while (outer) {
        while (inner) { continue; }
        break;
    }
    return 42;
}
)",
						                                                { .sizeBits = u_bits });
						ASSERT_EQ(cp_program.jumpTargets.size(), 2u);
						const cloth::LoopTarget *lt_outer = nullptr;
						for (const auto &[jump, target] : cp_program.jumpTargets) {
								if (!jump->isContinue()) lt_outer = target;
						}
						ASSERT_NE(lt_outer, nullptr);
						for (auto &[jump, target] : cp_program.jumpTargets) {
								if (jump->isContinue()) {
										ASSERT_NE(target, lt_outer);
										target = lt_outer;
								}
						}
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_route = LLVMGetNamedFunction(lm_module.get(), "cloth.route");
						ASSERT_NE(fn_route, nullptr);
						const LLVMValueRef ir_start = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_route));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_start), 1u);
						const LLVMBasicBlockRef bb_outerTest = LLVMGetSuccessor(ir_start, 0);
						const LLVMValueRef      ir_outerTest = LLVMGetBasicBlockTerminator(bb_outerTest);
						ASSERT_EQ(LLVMGetNumSuccessors(ir_outerTest), 2u);
						const LLVMValueRef ir_innerStart = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_outerTest, 0));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_innerStart), 1u);
						const LLVMValueRef ir_innerTest = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_innerStart, 0));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_innerTest), 2u);
						const LLVMValueRef ir_continue = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_innerTest, 0));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_continue), 1u);
						EXPECT_EQ(LLVMGetSuccessor(ir_continue, 0), bb_outerTest);
				}
		}

		TEST (BackendLowering, SkipsTheDoWhileConditionAfterBreakWithADeadContinue) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() {
    do { if (false) continue; break; } while (unused());
    return 42;
}
fn<bool> unused() = true;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth.unused"), nullptr);
				}
		}

		TEST (BackendLowering, KeepsADeadBreakFromOpeningAnEndlessLoop) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						for (const char *s_source :
						     { "fn<int> main() { while (true) { if (false) break; } }", "fn<int> main() { do { if (false) break; continue; } while (true); }" }) {
								SCOPED_TRACE(s_source);
								const backend::LoweredModule lm_module(checkProgram(s_source, { .sizeBits = u_bits }));
								ASSERT_NO_THROW(lm_module.verify());
								const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
								ASSERT_NE(fn_main, nullptr);
								for (LLVMBasicBlockRef bb = LLVMGetEntryBasicBlock(fn_main); bb; bb = LLVMGetNextBasicBlock(bb)) {
										EXPECT_NE(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(bb)), LLVMRet);
								}
						}
				}
		}

}
