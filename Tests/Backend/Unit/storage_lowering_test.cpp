// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <climits>
#include <cstddef>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/token.hpp>

namespace {

		using backend::test::checkProgram;
		using backend::test::nativeTargetWidths;

		TEST (BackendLowering, StoresAndComparesFullWidthEnumTagsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(typedef<enum> Mode { pub Off, pub On; }
typedef<struct> Setting { pub bool enabled, pub Mode mode; }
fn<int> main() { Setting s = {true, Mode.On}; return if (different(s.mode, Mode.Off)) 42 else 7; }
fn<bool> different(final Mode a, final Mode b) = a != b;)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMModuleRef     mod_module = lm_module.get();
						const LLVMTypeRef       ty_tag     = LLVMInt32TypeInContext(LLVMGetModuleContext(mod_module));
						const LLVMTargetDataRef td_layout  = LLVMGetModuleDataLayout(mod_module);
						const LLVMValueRef      fn_main    = LLVMGetNamedFunction(mod_module, "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_setting = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_setting), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_setting), 2u);
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_setting, 1), ty_tag);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_setting, 1), 4u);
						EXPECT_EQ(LLVMABISizeOfType(td_layout, ty_setting), 8u);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_layout, ty_setting), 4u);

						const LLVMValueRef fn_compare = LLVMGetNamedFunction(mod_module, "cloth.different");
						ASSERT_NE(fn_compare, nullptr);
						const LLVMValueRef ir_test = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_compare));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_test), LLVMICmp);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_test), LLVMIntNE);
						EXPECT_EQ(LLVMTypeOf(LLVMGetOperand(ir_test, 0)), ty_tag);
						EXPECT_EQ(LLVMGetOperand(ir_test, 0), LLVMGetParam(fn_compare, 0));
						EXPECT_EQ(LLVMGetOperand(ir_test, 1), LLVMGetParam(fn_compare, 1));
				}
		}

		TEST (BackendLowering, IndexesOneReadOnlyTablePerPayloadFieldUsingCheckedCaseValues) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						cloth::CheckedProgram     cp_program = checkProgram(R"(typedef<enum> Mode(def<string> label = "mode", pub def<usize> code = 7) {
    Hidden("hidden", 90), pub Off, pub On("on", 42);
}
fn<int> main() = (Mode.Off.code + read(Mode.On)) -> int;
fn<usize> read(final Mode mode) = mode.code;)",
						                                                    { .sizeBits = u_bits });
						const cloth::SymbolScope &ss_members = cp_program.units.front()->getGlobals().at("Mode").front().members;
						// Alter the checked selection independently of the declaration's literal.
						cp_program.enumPayloads.at(&ss_members.at("On").front())[1] = cp_program.enumPayloads.at(&ss_members.at("Off").front())[1];
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef ir_table = LLVMGetFirstGlobal(lm_module.get());
						ASSERT_NE(ir_table, nullptr);
						EXPECT_EQ(LLVMGetNextGlobal(ir_table), nullptr);
						EXPECT_EQ(LLVMGetLinkage(ir_table), LLVMPrivateLinkage);
						EXPECT_TRUE(LLVMIsGlobalConstant(ir_table));
						const LLVMTypeRef ty_table = LLVMGlobalGetValueType(ir_table);
						ASSERT_EQ(LLVMGetTypeKind(ty_table), LLVMArrayTypeKind);
						EXPECT_EQ(LLVMGetArrayLength2(ty_table), 3u);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMGetElementType(ty_table)), u_bits);
						const LLVMValueRef ir_values = LLVMGetInitializer(ir_table);
						for (unsigned u_index = 0; u_index < 3; ++u_index) {
								const LLVMValueRef ir_value = LLVMGetAggregateElement(ir_values, u_index);
								ASSERT_NE(LLVMIsAConstantInt(ir_value), nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(ir_value), u_index ? 7u : 90u);
						}
						const LLVMValueRef fn_read = LLVMGetNamedFunction(lm_module.get(), "cloth.read");
						ASSERT_NE(fn_read, nullptr);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetParam(fn_read, 0))), 32u);
				}
		}

		TEST (BackendLowering, NullableScalarsStoreAPresenceByteAndAnAlignedPayload) {
				for (const unsigned u_bits : nativeTargetWidths) {
						for (const std::string s_payload : { "int", "unsigned int<1>", "int<12>", "unsigned int<64>", "int<97>", "usize", "isize", "float<16>", "float",
						                                     "float<64>", "bool", "char", "Mode" }) {
								SCOPED_TRACE(::testing::Message() << s_payload << " on " << u_bits << "-bit target");
								const std::string            s_type       = s_payload + "?";
								const cloth::CheckedProgram  cp_program   = checkProgram("typedef<enum> Mode { pub Off; }\n"
								                                                            "fn<int> main() = if (identity(null) == null) 42 else 7;\nfn<" +
								                                                             s_type + "> identity(final " + s_type + " value) = value;",
								                                                         { .sizeBits = u_bits });
								const cloth::Symbol         &sym_identity = cp_program.units.front()->getGlobals().at("identity").front();
								const cloth::ResolvedType   &rt_type      = cp_program.declarations.at(&sym_identity).parameters.front();
								const cloth::ResolvedType    rt_payload   = rt_type.element();
								const cloth::StorageLayout   sl_nullable  = cp_program.storageLayout(rt_type).value();
								const cloth::StorageLayout   sl_payload   = cp_program.storageLayout(rt_payload).value();
								const backend::LoweredModule lm_module(cp_program);
								ASSERT_NO_THROW(lm_module.verify());
								const LLVMValueRef fn_identity = LLVMGetNamedFunction(lm_module.get(), "cloth.identity");
								ASSERT_NE(fn_identity, nullptr);
								const LLVMTypeRef       ty_nullable = LLVMTypeOf(LLVMGetParam(fn_identity, 0));
								const LLVMTargetDataRef td_layout   = LLVMGetModuleDataLayout(lm_module.get());
								ASSERT_EQ(LLVMGetTypeKind(ty_nullable), LLVMStructTypeKind);
								ASSERT_EQ(LLVMCountStructElementTypes(ty_nullable), 2u);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_nullable, 0)), 8u);
								const LLVMTypeRef ty_payload = LLVMStructGetTypeAtIndex(ty_nullable, 1);
								EXPECT_EQ(LLVMGetTypeKind(ty_payload) == LLVMIntegerTypeKind, !rt_payload.floating());
								EXPECT_EQ(LLVMSizeOfTypeInBits(td_layout, ty_payload), rt_payload.width ? rt_payload.width : sl_payload.size * CHAR_BIT);
								EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_nullable, 0), 0u);
								EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_nullable, 1), sl_payload.alignment);
								EXPECT_EQ(LLVMABISizeOfType(td_layout, ty_nullable), sl_nullable.size);
								EXPECT_EQ(LLVMABIAlignmentOfType(td_layout, ty_nullable), sl_nullable.alignment);
								EXPECT_EQ(LLVMGetReturnType(LLVMGlobalGetValueType(fn_identity)), ty_nullable);
						}
				}
		}

		TEST (BackendLowering, NullableBooleansStorePresenceAndTruthInSeparateBytes) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program =
						    checkProgram(R"(typedef<enum> Signal(pub def<bool?> flag = null) { pub Missing, pub Off(0), pub On(256 -> int?); }
fn<int> main() = if (identity(Signal.On.flag) == true) 42 else 7;
fn<bool?> identity(final bool? flag) = flag;)",
						                 { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_identity = LLVMGetNamedFunction(lm_module.get(), "cloth.identity");
						ASSERT_NE(fn_identity, nullptr);
						const LLVMTypeRef       ty_nullable = LLVMTypeOf(LLVMGetParam(fn_identity, 0));
						const LLVMTypeRef       ty_byte     = LLVMInt8TypeInContext(LLVMGetModuleContext(lm_module.get()));
						const LLVMTargetDataRef td_layout   = LLVMGetModuleDataLayout(lm_module.get());
						ASSERT_EQ(LLVMGetTypeKind(ty_nullable), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_nullable), 2u);
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_nullable, 0), ty_byte);
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_nullable, 1), ty_byte);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_nullable, 1), 1u);
						EXPECT_EQ(LLVMABISizeOfType(td_layout, ty_nullable), 2u);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_layout, ty_nullable), 1u);
						EXPECT_EQ(LLVMGetReturnType(LLVMGlobalGetValueType(fn_identity)), ty_nullable);

						const LLVMValueRef ir_table = LLVMGetFirstGlobal(lm_module.get());
						ASSERT_NE(ir_table, nullptr);
						const LLVMTypeRef ty_table = LLVMGlobalGetValueType(ir_table);
						ASSERT_EQ(LLVMGetTypeKind(ty_table), LLVMArrayTypeKind);
						ASSERT_EQ(LLVMGetElementType(ty_table), ty_nullable);
						ASSERT_EQ(LLVMGetArrayLength2(ty_table), 3u);
						for (unsigned u_case = 0; u_case < 3; ++u_case) {
								const LLVMValueRef ir_flag = LLVMGetAggregateElement(LLVMGetInitializer(ir_table), u_case);
								ASSERT_NE(ir_flag, nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetAggregateElement(ir_flag, 0)), u_case != 0);
								EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetAggregateElement(ir_flag, 1)), u_case == 2);
						}
				}
		}

		TEST (BackendLowering, UsesCheckedStorageForImmutableStructFieldsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(typedef<struct> Sample<T> { pub bool ready, pub T value; }
pub fn<int> main() = small(true, 42) + sized(true, 0);
fn<int> small(final bool flag, final int<12> n) {
    Sample<int<12>> sample := {flag, n};
    return if (sample.ready) sample.value -> int else 0;
}
fn<int> sized(final bool flag, final usize n) {
    Sample<usize> sample := {flag, n};
    return if (sample.ready) sample.value -> int else 0;
})",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTargetDataRef td_target = LLVMGetModuleDataLayout(lm_module.get());

						struct FieldCase {
								const char *function;
								unsigned    width, offset, size, alignment;
						};

						const unsigned u_word = u_bits / 8;
						for (const FieldCase fc_case :
						     { FieldCase{ .function = "cloth.small", .width = 12, .offset = 2, .size = 4, .alignment = 2 },
						       FieldCase{ .function = "cloth.sized", .width = u_bits, .offset = u_word, .size = 2 * u_word, .alignment = u_word } }) {
								SCOPED_TRACE(fc_case.function);
								const LLVMValueRef fn_read = LLVMGetNamedFunction(lm_module.get(), fc_case.function);
								ASSERT_NE(fn_read, nullptr);
								const LLVMValueRef ir_init = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_read));
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_init), LLVMInsertValue);
								const LLVMTypeRef ty_struct = LLVMTypeOf(ir_init);
								ASSERT_EQ(LLVMCountStructElementTypes(ty_struct), 2u);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_struct, 0)), 8u);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_struct, 1)), fc_case.width);
								EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_struct, 0), 0u);
								EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_struct, 1), fc_case.offset);
								EXPECT_EQ(LLVMABISizeOfType(td_target, ty_struct), fc_case.size);
								EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_struct), fc_case.alignment);
						}
				}
		}

		TEST (BackendLowering, StructRangeFieldsUseInlineStorageOnBothTargets) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(typedef<struct> Window {
    pub bool marked, pub range<int<12>> span, pub range<usize>? bounds, pub bool tail;
}
fn<int> main() { Window window = {true, -3..=2, null, false}; return if (window.marked) 42 else 1; })",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMModuleRef     mod_module  = lm_module.get();
						const LLVMContextRef    ctx_context = LLVMGetModuleContext(mod_module);
						const LLVMTargetDataRef td_layout   = LLVMGetModuleDataLayout(mod_module);
						const LLVMValueRef      fn_main     = LLVMGetNamedFunction(mod_module, "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_struct = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_struct), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_struct), 4u);
						const LLVMTypeRef ty_span      = backend::detail::RangeValue::type(LLVMIntTypeInContext(ctx_context, 12));
						const LLVMTypeRef ty_wordRange = backend::detail::RangeValue::type(LLVMIntTypeInContext(ctx_context, u_bits));
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_struct, 1), ty_span);
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_struct, 2), backend::detail::nullable::type(ty_wordRange));
						const unsigned u_word = u_bits / CHAR_BIT;
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_struct, 1), 2u);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_struct, 2), 8u);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_struct, 3), 8u + 4u * u_word);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_layout, ty_struct), u_word);
						EXPECT_EQ(LLVMABISizeOfType(td_layout, ty_struct), 8u + 5u * u_word);
				}
		}

		TEST (BackendLowering, NullableStructLocalsUseTheCheckedPayloadAlignment) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program = checkProgram(R"(typedef<struct> Sample { pub bool ready, pub usize word; }
fn<int> main() { Sample? sample = {false, 0}; return if (sample == null) 7 else sample.word -> int; })",
						                                                      { .sizeBits = u_bits });
						ASSERT_EQ(cp_program.localTypes.size(), 1u);
						const cloth::ResolvedType   &rt_nullable = cp_program.localTypes.begin()->second;
						const cloth::StorageLayout   sl_nullable = cp_program.storageLayout(rt_nullable).value();
						const cloth::StructLayout   &sl_payload  = cp_program.structLayouts.at(rt_nullable.element());
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTargetDataRef td_target = LLVMGetModuleDataLayout(lm_module.get());
						const LLVMValueRef      fn_main   = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_NE(ir_slot, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_nullable = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_nullable), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_nullable), 2u);
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_nullable, 0), LLVMInt8TypeInContext(LLVMGetModuleContext(lm_module.get())));
						EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_nullable, 0), 0u);
						EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_nullable, 1), sl_payload.storage.alignment);
						EXPECT_EQ(LLVMABISizeOfType(td_target, ty_nullable), sl_nullable.size);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_nullable), sl_nullable.alignment);
						const LLVMTypeRef ty_payload = LLVMStructGetTypeAtIndex(ty_nullable, 1);
						ASSERT_EQ(LLVMGetTypeKind(ty_payload), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_payload), 2u);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_payload, 1)), u_bits);
						EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_payload, 1), sl_payload.fieldOffsets.at(sl_payload.fields.at(1).symbol));
				}
		}

		TEST (BackendLowering, GuardedStructFieldReadsTheTargetSizedFieldOnThePresentEdge) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(typedef<struct> Sample { pub bool flag, pub usize word; }
fn<usize?> read(final bool present, final usize word) {
    Sample full := {false, word};
    Sample? sample := if (present) full else null;
    return sample?.word;
}
fn<int> main() = (read(true, 42) ?: 7) -> int;)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_read = LLVMGetNamedFunction(lm_module.get(), "cloth.read");
						ASSERT_NE(fn_read, nullptr);
						const LLVMBasicBlockRef bb_end    = LLVMGetLastBasicBlock(fn_read);
						const LLVMValueRef      ir_return = LLVMGetBasicBlockTerminator(bb_end);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
						const LLVMValueRef ir_result = LLVMGetOperand(ir_return, 0);
						ASSERT_NE(LLVMIsAPHINode(ir_result), nullptr);
						ASSERT_EQ(LLVMCountIncoming(ir_result), 2u);
						const unsigned u_absent = LLVMIsNull(LLVMGetIncomingValue(ir_result, 0)) ? 0u : 1u;
						ASSERT_TRUE(LLVMIsNull(LLVMGetIncomingValue(ir_result, u_absent)));
						const LLVMBasicBlockRef bb_present = LLVMGetIncomingBlock(ir_result, 1 - u_absent);
						const LLVMValueRef      ir_branch  = LLVMGetBasicBlockTerminator(LLVMGetIncomingBlock(ir_result, u_absent));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
						ASSERT_TRUE(LLVMIsConditional(ir_branch));
						EXPECT_EQ(LLVMGetSuccessor(ir_branch, 0), bb_present);
						EXPECT_EQ(LLVMGetSuccessor(ir_branch, 1), bb_end);
						const LLVMValueRef ir_present = LLVMGetIncomingValue(ir_result, 1 - u_absent);
						ASSERT_NE(LLVMIsAInsertValueInst(ir_present), nullptr);
						const LLVMValueRef ir_word = LLVMGetOperand(ir_present, 1);
						ASSERT_NE(LLVMIsAExtractValueInst(ir_word), nullptr);
						EXPECT_EQ(LLVMGetInstructionParent(ir_word), bb_present);
						EXPECT_EQ(LLVMTypeOf(ir_word), LLVMIntTypeInContext(LLVMGetModuleContext(lm_module.get()), u_bits));
				}
		}

		TEST (BackendLowering, AbsentScalarEqualityIgnoresTheUnusedPayload) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram  cp_program = checkProgram("fn<int> main() { usize? value := null; return 42; }", { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						const LLVMContextRef         ctx_context = LLVMGetModuleContext(lm_module.get());
						const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> ir_builder(LLVMCreateBuilderInContext(ctx_context), LLVMDisposeBuilder);
						const backend::detail::ScalarLowering                                   sl_scalars(lm_module.get(), ir_builder.get(), cp_program.layout);
						ASSERT_EQ(cp_program.localTypes.size(), 1u);
						const cloth::ResolvedType &rt_type    = cp_program.localTypes.begin()->second;
						const LLVMTypeRef          ty_payload = sl_scalars.type(rt_type.element());
						const LLVMValueRef         ir_absent  = LLVMConstNull(backend::detail::nullable::type(ty_payload));
						// Cloth source initializes an absent payload to zero. Give it poison to check that equality masks it.
						const LLVMValueRef ir_absentPoison =
						    backend::detail::nullable::pack(ir_builder.get(), LLVMGetPoison(ty_payload), LLVMConstNull(LLVMInt8TypeInContext(ctx_context)));
						const LLVMValueRef ir_present = backend::detail::nullable::presentConstant(LLVMConstNull(ty_payload));
						const LLVMTypeRef  ty_bool    = LLVMInt1TypeInContext(ctx_context);
						EXPECT_EQ(sl_scalars.compare(cloth::OEqual, ir_absentPoison, ir_absent, rt_type), LLVMConstAllOnes(ty_bool));
						EXPECT_EQ(sl_scalars.compare(cloth::ONotEqual, ir_absent, ir_absentPoison, rt_type), LLVMConstNull(ty_bool));
						EXPECT_EQ(sl_scalars.compare(cloth::OEqual, ir_present, ir_absentPoison, rt_type), LLVMConstNull(ty_bool));
						EXPECT_EQ(sl_scalars.compare(cloth::ONotEqual, ir_absentPoison, ir_present, rt_type), LLVMConstAllOnes(ty_bool));
				}
		}

		TEST (BackendLowering, EmbedsNestedStructFieldsAtTheirTargetAlignment) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(typedef<struct> Inner<T> { pub bool ready, pub T word, pub int<12> value; }
typedef<struct> Sample { pub bool first, pub Inner<usize> inner, pub bool last; }
fn<int> main() { Sample sample = {false, {true, 1, 42}, false}; sample.inner.value = 7; return sample.inner.value -> int; })",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTargetDataRef td_layout = LLVMGetModuleDataLayout(lm_module.get());
						const LLVMValueRef      fn_main   = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_sample = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_sample), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_sample), 3u);
						const LLVMTypeRef ty_inner = LLVMStructGetTypeAtIndex(ty_sample, 1);
						ASSERT_EQ(LLVMGetTypeKind(ty_inner), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_inner), 3u);
						const unsigned u_word = u_bits / 8;
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_inner, 1)), u_bits);
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_inner, 2)), 12u);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_inner, 1), u_word);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_inner, 2), 2 * u_word);
						EXPECT_EQ(LLVMABISizeOfType(td_layout, ty_inner), 3 * u_word);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_layout, ty_inner), u_word);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_sample, 1), u_word);
						EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_sample, 2), 4 * u_word);
						EXPECT_EQ(LLVMABISizeOfType(td_layout, ty_sample), 5 * u_word);
						EXPECT_EQ(LLVMABIAlignmentOfType(td_layout, ty_sample), u_word);
				}
		}

		TEST (BackendLowering, StoresIntoTheStructFieldSelectedByCheckedFactsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						cloth::CheckedProgram      cp_program = checkProgram(R"(typedef<struct> Pair { pub int<12> left, pub int<12> right; }
fn<int> main() { Pair pair = {42, 0}; pair.left = 7; return pair.right -> int; })",
						                                                     { .sizeBits = u_bits });
						const cloth::StructLayout &sl_pair    = cp_program.structLayouts.begin()->second;
						ASSERT_EQ(sl_pair.fields.size(), 2u);
						// Redirect only the write. Its source still spells the first field.
						for (cloth::ExpressionFacts::value_type &ef_value : cp_program.expressions) {
								if (ef_value.second.symbol == sl_pair.fields[0].symbol) ef_value.second.symbol = sl_pair.fields[1].symbol;
						}
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTargetDataRef td_layout = LLVMGetModuleDataLayout(lm_module.get());
						const LLVMBasicBlockRef bb_entry  = LLVMGetEntryBasicBlock(LLVMGetNamedFunction(lm_module.get(), "main"));
						const LLVMValueRef      ir_slot   = LLVMGetFirstInstruction(bb_entry);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						const LLVMTypeRef ty_pair = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_pair), LLVMStructTypeKind);
						unsigned u_fieldStores = 0;
						for (LLVMValueRef ir_inst = LLVMGetNextInstruction(ir_slot); ir_inst; ir_inst = LLVMGetNextInstruction(ir_inst)) {
								if (LLVMGetInstructionOpcode(ir_inst) != LLVMStore) continue;
								const LLVMValueRef ir_address = LLVMGetOperand(ir_inst, 1);
								if (ir_address == ir_slot) continue;
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_address), LLVMGetElementPtr);
								EXPECT_EQ(LLVMGetGEPSourceElementType(ir_address), ty_pair);
								EXPECT_EQ(LLVMGetOperand(ir_address, 0), ir_slot);
								ASSERT_EQ(LLVMGetNumOperands(ir_address), 3);
								EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetOperand(ir_address, 1)), 0u);
								EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetOperand(ir_address, 2)), 1u);
								EXPECT_EQ(LLVMOffsetOfElement(td_layout, ty_pair, 1), sl_pair.fieldOffsets.at(sl_pair.fields[1].symbol));
								const LLVMValueRef ir_value = LLVMGetOperand(ir_inst, 0);
								ASSERT_NE(LLVMIsAConstantInt(ir_value), nullptr);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_value)), 12u);
								EXPECT_EQ(LLVMConstIntGetZExtValue(ir_value), 7u);
								EXPECT_EQ(LLVMGetAlignment(ir_inst), LLVMABIAlignmentOfType(td_layout, LLVMTypeOf(ir_value)));
								++u_fieldStores;
						}
						EXPECT_EQ(u_fieldStores, 1u);
				}
		}

		TEST (BackendLowering, WritesAndReadsOneIntegerSlotOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram("pub fn<int> main() { int answer = 42; answer = 7; return answer; }", { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTargetDataRef td_layout = LLVMGetModuleDataLayout(lm_module.get());
						EXPECT_EQ(LLVMPointerSize(td_layout) * CHAR_BIT, u_bits);
						const LLVMTypeRef  ty_integer  = LLVMInt32TypeInContext(LLVMGetModuleContext(lm_module.get()));
						const unsigned     u_alignment = LLVMABIAlignmentOfType(td_layout, ty_integer);
						const LLVMValueRef fn_main     = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMBasicBlockRef   bb_entry = LLVMGetEntryBasicBlock(fn_main);
						std::vector<LLVMValueRef> v_instructions;
						for (LLVMValueRef ir_instruction = LLVMGetFirstInstruction(bb_entry); ir_instruction; ir_instruction = LLVMGetNextInstruction(ir_instruction)) {
								v_instructions.push_back(ir_instruction);
						}
						ASSERT_EQ(v_instructions.size(), 5u);
						const LLVMValueRef ir_slot = v_instructions[0];
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_slot), LLVMAlloca);
						EXPECT_EQ(LLVMGetAllocatedType(ir_slot), ty_integer);
						EXPECT_EQ(LLVMGetAlignment(ir_slot), LLVMPreferredAlignmentOfType(td_layout, ty_integer));
						for (const std::size_t st_index : { 1u, 2u }) {
								const LLVMValueRef ir_store = v_instructions[st_index];
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_store), LLVMStore);
								EXPECT_EQ(LLVMGetAlignment(ir_store), u_alignment);
								EXPECT_EQ(LLVMGetOperand(ir_store, 1), ir_slot);
								const LLVMValueRef ir_value = LLVMGetOperand(ir_store, 0);
								ASSERT_NE(LLVMIsAConstantInt(ir_value), nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(ir_value), st_index == 1 ? 42u : 7u);
						}
						const LLVMValueRef ir_load = v_instructions[3];
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_load), LLVMLoad);
						EXPECT_EQ(LLVMGetAlignment(ir_load), u_alignment);
						EXPECT_EQ(LLVMGetOperand(ir_load, 0), ir_slot);
						const LLVMValueRef ir_ret = v_instructions[4];
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_ret), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_ret, 0), ir_load);
				}
		}

		TEST (BackendLowering, WritesTheLocalSelectedByCheckedFacts) {
				cloth::CheckedProgram cp_program = checkProgram("fn<int> main() { int first = 42; def second = 0; first = 7; return second; }");
				const cloth::Token   *t_second   = nullptr;
				for (const decltype(cp_program.localTypes)::value_type &lt_local : cp_program.localTypes) {
						if (lt_local.first->getLexeme() == "second") t_second = lt_local.first;
				}
				ASSERT_NE(t_second, nullptr);
				for (decltype(cp_program.references)::value_type &ref_use : cp_program.references) {
						if (ref_use.first->getLexeme() == "first") ref_use.second = t_second;
				}
				const backend::LoweredModule lm_module(cp_program);
				ASSERT_NO_THROW(lm_module.verify());
				const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
				ASSERT_NE(fn_main, nullptr);
				const LLVMValueRef ir_ret = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_main));
				ASSERT_NE(ir_ret, nullptr);
				const LLVMValueRef ir_read = LLVMGetOperand(ir_ret, 0);
				ASSERT_NE(LLVMIsALoadInst(ir_read), nullptr);
				const LLVMValueRef ir_write = LLVMGetPreviousInstruction(ir_read);
				ASSERT_NE(ir_write, nullptr);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_write), LLVMStore);
				EXPECT_EQ(LLVMGetOperand(ir_write, 1), LLVMGetOperand(ir_read, 0));
		}

		TEST (BackendLowering, StoredIntegerRangesUseTheCheckedEndpointAndFlagLayout) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram  cp_program = checkProgram(R"(fn<int> main() {
    def small := int<1>::min..int<1>::max;
    def narrow := int<12>::min..=int<12>::max;
    def wide := int<65>::min..=int<65>::max;
    def largest := int<65536>::min..int<65536>::max;
    def word := usize::min..=usize::max;
    return 42;
})",
						                                                       { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						backend::detail::ValueTypes vt_types(lm_module.get(), cp_program);
						const LLVMTargetDataRef     td_target = LLVMGetModuleDataLayout(lm_module.get());
						ASSERT_EQ(cp_program.localTypes.size(), 5u);
						for (const auto &[name, range] : cp_program.localTypes) {
								SCOPED_TRACE(range.spelling());
								const cloth::ResolvedType *rt_endpoint = cloth::semantic::rangeEndpoint(range);
								ASSERT_NE(rt_endpoint, nullptr);
								const LLVMTypeRef ty_endpoint = vt_types.get(*rt_endpoint);
								const LLVMTypeRef ty_range    = vt_types.localType(range);
								ASSERT_NE(ty_range, nullptr);
								ASSERT_EQ(LLVMCountStructElementTypes(ty_range), 3u);
								EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_range, 0), ty_endpoint);
								EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_range, 1), ty_endpoint);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(ty_range, 2)), 8u);
								const auto sl_endpoint = cp_program.storageLayout(*rt_endpoint).value();
								const auto sl_range    = cp_program.storageLayout(range).value();
								EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_range, 1), sl_endpoint.size);
								EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_range, 2), 2 * sl_endpoint.size);
								EXPECT_EQ(LLVMABISizeOfType(td_target, ty_range), sl_range.size);
								EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_range), sl_range.alignment);
						}
				}
		}

		TEST (BackendLowering, NullableIntegerRangeLocalsAlignTheRangeAfterThePresenceByte) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram  cp_program = checkProgram(R"(fn<int> main() {
    range<int<1>>? bit = null;
    range<unsigned int<12>>? small = 0..0;
    range<int<65>>? wide = -1..=0;
    range<unsigned int<65536>>? largest = null;
    range<usize>? word = 0..0;
    return 42;
})",
						                                                       { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						backend::detail::ValueTypes vt_types(lm_module.get(), cp_program);
						const LLVMTargetDataRef     td_target = LLVMGetModuleDataLayout(lm_module.get());
						ASSERT_EQ(cp_program.localTypes.size(), 5u);
						for (const auto &[name, range] : cp_program.localTypes) {
								SCOPED_TRACE(range.spelling());
								const LLVMTypeRef ty_nullable = vt_types.localType(range);
								ASSERT_NE(ty_nullable, nullptr);
								ASSERT_EQ(LLVMGetTypeKind(ty_nullable), LLVMStructTypeKind);
								ASSERT_EQ(LLVMCountStructElementTypes(ty_nullable), 2u);
								EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_nullable, 0), LLVMInt8TypeInContext(LLVMGetModuleContext(lm_module.get())));
								EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_nullable, 1), vt_types.localType(range.element()));
								const cloth::StorageLayout sl_range    = cp_program.storageLayout(range.element()).value();
								const cloth::StorageLayout sl_nullable = cp_program.storageLayout(range).value();
								EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_nullable, 0), 0u);
								EXPECT_EQ(LLVMOffsetOfElement(td_target, ty_nullable, 1), sl_range.alignment);
								EXPECT_EQ(LLVMABISizeOfType(td_target, ty_nullable), sl_nullable.size);
								EXPECT_EQ(LLVMABIAlignmentOfType(td_target, ty_nullable), sl_nullable.alignment);
						}
				}
		}

		TEST (BackendLowering, StringLiteralStoresItsUtf8BytesAndTargetSizedByteLength) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram cp_program =
						    checkProgram(R"(fn<int> main() { string text = "A\0é😀"; return text::size -> int; })", { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMModuleRef mod_module = lm_module.get();
						const LLVMValueRef  ir_data    = LLVMGetFirstGlobal(mod_module);
						ASSERT_NE(ir_data, nullptr);
						EXPECT_EQ(LLVMGetLinkage(ir_data), LLVMPrivateLinkage);
						EXPECT_TRUE(LLVMIsGlobalConstant(ir_data));
						const LLVMValueRef ir_bytes = LLVMGetInitializer(ir_data);
						ASSERT_TRUE(LLVMIsConstantString(ir_bytes));
						std::size_t st_size = 0;
						const char *c_bytes = LLVMGetAsString(ir_bytes, &st_size);
						EXPECT_EQ(std::string_view(c_bytes, st_size), std::string_view("A\0\xC3\xA9\xF0\x9F\x98\x80\0", 9));
						const LLVMValueRef fn_main = LLVMGetNamedFunction(mod_module, "main");
						const LLVMValueRef ir_slot = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_main));
						ASSERT_NE(LLVMIsAAllocaInst(ir_slot), nullptr);
						const LLVMTypeRef ty_text = LLVMGetAllocatedType(ir_slot);
						ASSERT_EQ(LLVMGetTypeKind(ty_text), LLVMStructTypeKind);
						ASSERT_EQ(LLVMCountStructElementTypes(ty_text), 2u);
						EXPECT_EQ(LLVMGetTypeKind(LLVMStructGetTypeAtIndex(ty_text, 0)), LLVMPointerTypeKind);
						EXPECT_EQ(LLVMStructGetTypeAtIndex(ty_text, 1), LLVMIntTypeInContext(LLVMGetModuleContext(mod_module), u_bits));
						const LLVMTargetDataRef    td_target = LLVMGetModuleDataLayout(mod_module);
						const cloth::StorageLayout sl_text{ .size = LLVMABISizeOfType(td_target, ty_text), .alignment = LLVMABIAlignmentOfType(td_target, ty_text) };
						EXPECT_EQ(cp_program.storageLayout(cloth::ResolvedType(cloth::KString)), sl_text);
						const LLVMValueRef ir_store = LLVMGetNextInstruction(ir_slot);
						ASSERT_NE(LLVMIsAStoreInst(ir_store), nullptr);
						const LLVMValueRef ir_text = LLVMGetOperand(ir_store, 0);
						EXPECT_EQ(LLVMGetAggregateElement(ir_text, 0), ir_data);
						EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetAggregateElement(ir_text, 1)), 8u);
				}
		}

		TEST (BackendLowering, ClassHandleWidthIsIndependentOfPointerWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const cloth::CheckedProgram  cp_program = checkProgram(R"(typedef<class> Marker { pub Marker(int tag) : () {} }
fn<Marker> make() = Marker::new(7);
fn<int> main() { Marker[] items = [make()]; return if (items[0] === items[0]) 42 else 1; })",
						                                                       { .sizeBits = u_bits });
						const backend::LoweredModule lm_module(cp_program);
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMTypeRef ty_handle = LLVMInt64TypeInContext(LLVMGetModuleContext(lm_module.get()));
						for (const char *s_name : { "cloth_rt_object_create", "cloth.make" }) {
								const LLVMValueRef fn_make = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_make, nullptr);
								EXPECT_EQ(LLVMGetReturnType(LLVMGlobalGetValueType(fn_make)), ty_handle);
						}
						const auto it_array = std::ranges::find_if(cp_program.localTypes, [] (const auto &local) { return local.second.array(); });
						ASSERT_NE(it_array, cp_program.localTypes.end());
						EXPECT_EQ(cp_program.arrayDataLayout(it_array->second, 2),
						          (cloth::StorageLayout{ 16, LLVMABIAlignmentOfType(LLVMGetModuleDataLayout(lm_module.get()), ty_handle) }));
				}
		}

}
