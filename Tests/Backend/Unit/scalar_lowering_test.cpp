// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>

#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace {

		using backend::test::checkProgram;
		using backend::test::nativeTargetWidths;

		void expectReturn (const cloth::CheckedProgram &program, unsigned expected) {
				const backend::LoweredModule lm_module(program);
				const LLVMModuleRef          mod_module = lm_module.get();
				ASSERT_EQ(LLVMVerifyModule(mod_module, LLVMReturnStatusAction, nullptr), 0);
				const LLVMValueRef fn_main = LLVMGetNamedFunction(mod_module, "main");
				ASSERT_NE(fn_main, nullptr);
				EXPECT_EQ(LLVMGetFirstFunction(mod_module), fn_main);
				EXPECT_EQ(LLVMGetNextFunction(fn_main), nullptr);
				EXPECT_EQ(LLVMGetLinkage(fn_main), LLVMExternalLinkage);
				EXPECT_EQ(LLVMGetFunctionCallConv(fn_main), LLVMCCallConv);
				const LLVMTypeRef ty_function = LLVMGlobalGetValueType(fn_main);
				EXPECT_EQ(LLVMCountParamTypes(ty_function), 0u);
				EXPECT_FALSE(LLVMIsFunctionVarArg(ty_function));
				EXPECT_EQ(LLVMGetReturnType(ty_function), LLVMInt32TypeInContext(LLVMGetModuleContext(mod_module)));
				ASSERT_EQ(LLVMCountBasicBlocks(fn_main), 1u);
				const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_main);
				const LLVMValueRef      ir_ret   = LLVMGetBasicBlockTerminator(bb_entry);
				ASSERT_NE(ir_ret, nullptr);
				EXPECT_EQ(LLVMGetFirstInstruction(bb_entry), ir_ret);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_ret), LLVMRet);
				ASSERT_EQ(LLVMGetNumOperands(ir_ret), 1);
				const LLVMValueRef val_result = LLVMGetOperand(ir_ret, 0);
				ASSERT_NE(LLVMIsAConstantInt(val_result), nullptr);
				EXPECT_EQ(LLVMConstIntGetZExtValue(val_result), expected);
		}

		TEST (BackendLowering, ReturnsTheLiteralFromTheSelectedEntryOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("pub fn<int> main () = 42;", { .sizeBits = u_bits }), 42);
						expectReturn(checkProgram("pub fn<int> main () {\n    return 42;\n}", { .sizeBits = u_bits }), 42);
						expectReturn(checkProgram("fn<int> helper() { return 99; }\nfn<int<32>> main() = 0x7;", { .sizeBits = u_bits }), 7);
						expectReturn(checkProgram("fn<int> main() = 0;", { .sizeBits = u_bits }), 0);
						expectReturn(checkProgram("fn<int> main() = 2147483647;", { .sizeBits = u_bits }), 2147483647);
				}
		}

		TEST (BackendLowering, ReadsTheLiteralValueFromCheckedFacts) {
				for (const char *s_source : { "pub fn<int> main () = 42;", "pub fn<int> main () { return 42; }" }) {
						SCOPED_TRACE(s_source);
						cloth::CheckedProgram cp_program = checkProgram(s_source);
						ASSERT_EQ(cp_program.expressions.size(), 1u);
						cp_program.expressions.begin()->second.numericConstant = cloth::IntegerConstant{ .magnitude = { 7 } };
						expectReturn(cp_program, 7);
				}
		}

		TEST (BackendLowering, ReturnsImmutableIntegerLocalsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("pub fn<int> main() { int answer := 42; return answer; }", { .sizeBits = u_bits }), 42);
						expectReturn(checkProgram("pub fn<int> main() { def answer := 7; return answer; }", { .sizeBits = u_bits }), 7);
						expectReturn(checkProgram("fn<int> main() { int<32> source := 42; def copy := source; int other := 7; return copy; }", { .sizeBits = u_bits }), 42);
						expectReturn(checkProgram("fn<int> main() { int caf\u00e9 := 7; return cafe\u0301; }", { .sizeBits = u_bits }), 7);
				}
		}

		TEST (BackendLowering, UsesTheEnumCaseSelectedByTheFrontend) {
				std::ostringstream oss_source;
				oss_source << "typedef<enum> Mode { pub Zulu";
				for (unsigned u_index = 1; u_index < 256; ++u_index) oss_source << ", Hidden" << u_index;
				oss_source << ", pub Alpha; }\nfn<int> main() = Mode.Zulu -> int;";
				cloth::CheckedProgram     cp_program = checkProgram(oss_source.str());
				const cloth::SymbolScope &ss_cases   = cp_program.units.front()->getGlobals().at("Mode").front().members;
				const cloth::Symbol      &sym_zulu = ss_cases.at("Zulu").front(), &sym_alpha = ss_cases.at("Alpha").front();
				EXPECT_EQ(sym_zulu.enumCaseOrdinal, 0u);
				EXPECT_EQ(sym_alpha.enumCaseOrdinal, 256u);
				// Both cases have the same nominal type. Only the selected declaration changes.
				for (cloth::ExpressionFacts::value_type &ef_value : cp_program.expressions) {
						if (ef_value.second.symbol == &sym_zulu) ef_value.second.symbol = &sym_alpha;
				}
				expectReturn(cp_program, 256u);
		}

		TEST (BackendLowering, ReadsTheLocalSelectedByCheckedFacts) {
				cloth::CheckedProgram cp_program = checkProgram("fn<int> main() { int first := 42; int second := 7; return first; }");
				const cloth::Token   *t_second   = nullptr;
				for (const decltype(cp_program.localTypes)::value_type &lt_local : cp_program.localTypes) {
						if (lt_local.first->getLexeme() == "second") t_second = lt_local.first;
				}
				ASSERT_NE(t_second, nullptr);
				for (cloth::ExpressionFacts::value_type &ef_value : cp_program.expressions) {
						if (ef_value.second.binding) ef_value.second.binding = t_second;
				}
				expectReturn(cp_program, 7);
		}

		TEST (BackendLowering, InlineIntegerMembershipComparesAtTheCheckedWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = if (signedMember(0, -1, 1) && unsignedMember(1, 0, 1)) 42 else 0;
fn<bool> signedMember(final int<65> n, final int<65> low, final int<65> high) = n : low..high;
fn<bool> unsignedMember(final usize n, final usize low, final usize high) = low..=high == n;)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						for (const bool b_signed : { true, false }) {
								const LLVMValueRef fn_member = LLVMGetNamedFunction(lm_module.get(), b_signed ? "cloth.signedMember" : "cloth.unsignedMember");
								ASSERT_NE(fn_member, nullptr);
								std::vector<LLVMIntPredicate> v_predicates;
								for (LLVMValueRef ir = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_member)); ir; ir = LLVMGetNextInstruction(ir)) {
										const LLVMOpcode op = LLVMGetInstructionOpcode(ir);
										EXPECT_NE(op, LLVMInsertValue);
										EXPECT_NE(op, LLVMExtractValue);
										if (op != LLVMICmp) continue;
										v_predicates.push_back(LLVMGetICmpPredicate(ir));
										EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(ir, 0))), b_signed ? 65u : u_bits);
								}
								EXPECT_EQ(v_predicates, (std::vector<LLVMIntPredicate>{ b_signed ? LLVMIntSLE : LLVMIntULE, b_signed ? LLVMIntSLT : LLVMIntULE }));
						}
				}
		}

		TEST (BackendLowering, RangeEqualityComparesBothEndpointsAtTheirFullWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = if (wide(0, 1, 0, 1) && word(0, 1, 1, 0)) 42 else 1;
fn<bool> wide(final int<65> start, final int<65> end, final int<65> otherStart, final int<65> otherEnd) = start..=end == otherStart..=otherEnd;
fn<bool> word(final usize start, final usize end, final usize otherStart, final usize otherEnd) = start..end != otherStart..otherEnd;)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						for (const auto &[s_name, u_width] : { std::pair{ "cloth.wide", 65u }, std::pair{ "cloth.word", u_bits } }) {
								const LLVMValueRef fn_compare = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_compare, nullptr);
								unsigned u_comparisons = 0;
								for (LLVMValueRef ir = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_compare)); ir; ir = LLVMGetNextInstruction(ir)) {
										if (LLVMGetInstructionOpcode(ir) != LLVMICmp) continue;
										EXPECT_EQ(LLVMGetICmpPredicate(ir), LLVMIntEQ);
										EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(ir, 0))), u_width);
										++u_comparisons;
								}
								EXPECT_EQ(u_comparisons, 2u);
						}
				}
		}

		void expectWrappingParameterOperation (const cloth::CheckedProgram &program, const char *functionName, LLVMOpcode opcode) {
				const backend::LoweredModule lm_module(program);
				ASSERT_NO_THROW(lm_module.verify());
				const LLVMValueRef fn_helper = LLVMGetNamedFunction(lm_module.get(), functionName);
				ASSERT_NE(fn_helper, nullptr);
				ASSERT_EQ(LLVMCountParams(fn_helper), 2u);
				const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_helper));
				const LLVMValueRef ir_result = LLVMGetOperand(ir_return, 0);
				ASSERT_NE(LLVMIsABinaryOperator(ir_result), nullptr);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_result), opcode);
				EXPECT_EQ(LLVMTypeOf(ir_result), LLVMInt32TypeInContext(LLVMGetModuleContext(lm_module.get())));
				EXPECT_EQ(LLVMGetOperand(ir_result, 0), LLVMGetParam(fn_helper, 0));
				EXPECT_EQ(LLVMGetOperand(ir_result, 1), LLVMGetParam(fn_helper, 1));
				EXPECT_FALSE(LLVMGetNSW(ir_result));
				EXPECT_FALSE(LLVMGetNUW(ir_result));
		}

		TEST (BackendLowering, AddsTwoIntegerParametersWithWrappingSemanticsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectWrappingParameterOperation(checkProgram("pub fn<int> main() = add(40, 2);\nfn<int> add(final int left, final int right) = left + right;",
						                                              { .sizeBits = u_bits }),
						                                 "cloth.add", LLVMAdd);
						expectReturn(checkProgram("fn<int> main() = 2147483647 + 1;", { .sizeBits = u_bits }), 0x80000000u);
				}
		}

		TEST (BackendLowering, SubtractsTwoIntegerParametersWithWrappingSemanticsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectWrappingParameterOperation(
						    checkProgram("pub fn<int> main() = subtract(44, 2);\nfn<int> subtract(final int left, final int right) = left - right;",
						                 { .sizeBits = u_bits }),
						    "cloth.subtract", LLVMSub);
						expectReturn(checkProgram("fn<int> main() = (0 - 2147483647 - 1) - 1;", { .sizeBits = u_bits }), 2147483647u);
				}
		}

		TEST (BackendLowering, MultipliesTwoIntegerParametersWithWrappingSemanticsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectWrappingParameterOperation(
						    checkProgram("pub fn<int> main() = multiply(6, 7);\nfn<int> multiply(final int left, final int right) = left * right;", { .sizeBits = u_bits }),
						    "cloth.multiply", LLVMMul);
						expectReturn(checkProgram("fn<int> main() = 2147483647 * 2;", { .sizeBits = u_bits }), 0xfffffffeu);
						expectReturn(checkProgram("fn<int> main() = 65536 * 65536;", { .sizeBits = u_bits }), 0u);
				}
		}

		TEST (BackendLowering, NegatesAnIntegerOperandOnceWithWrappingSemanticsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = negate(-42);
fn<int> negate(final int value) = -operand(value);
fn<int> operand(final int value) = value;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_negate = LLVMGetNamedFunction(lm_module.get(), "cloth.negate");
						ASSERT_NE(fn_negate, nullptr);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_negate);
						const LLVMValueRef      ir_call  = LLVMGetFirstInstruction(bb_entry);
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_call), LLVMGetNamedFunction(lm_module.get(), "cloth.operand"));
						EXPECT_EQ(LLVMGetOperand(ir_call, 0), LLVMGetParam(fn_negate, 0));

						const LLVMValueRef ir_negation = LLVMGetNextInstruction(ir_call);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_negation), LLVMSub);
						EXPECT_EQ(LLVMTypeOf(ir_negation), LLVMInt32TypeInContext(LLVMGetModuleContext(lm_module.get())));
						EXPECT_TRUE(LLVMIsNull(LLVMGetOperand(ir_negation, 0)));
						EXPECT_EQ(LLVMGetOperand(ir_negation, 1), ir_call);
						EXPECT_FALSE(LLVMGetNSW(ir_negation));
						EXPECT_FALSE(LLVMGetNUW(ir_negation));
						const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(bb_entry);
						ASSERT_EQ(LLVMGetNextInstruction(ir_negation), ir_return);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_return, 0), ir_negation);
				}
		}

		TEST (BackendLowering, NegatesIntegerLiteralsIncludingTheSignedMinimumOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("fn<int> main() = -42;", { .sizeBits = u_bits }), 0xffffffd6u);
						expectReturn(checkProgram("fn<int> main() = -(-42);", { .sizeBits = u_bits }), 42u);
						expectReturn(checkProgram("fn<int> main() = -0;", { .sizeBits = u_bits }), 0u);
						expectReturn(checkProgram("fn<int> main() = -2147483648;", { .sizeBits = u_bits }), 0x80000000u);
						expectReturn(checkProgram("fn<int> main() = -(-2147483648);", { .sizeBits = u_bits }), 0x80000000u);
				}
		}

		TEST (BackendLowering, UnaryPlusReturnsItsOperandDirectlyOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(
						    checkProgram("pub fn<int> main() = +positive(42);\nfn<int> positive(final int value) = +value;", { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_positive = LLVMGetNamedFunction(lm_module.get(), "cloth.positive");
						ASSERT_NE(fn_positive, nullptr);
						const LLVMBasicBlockRef bb_positive    = LLVMGetEntryBasicBlock(fn_positive);
						const LLVMValueRef      ir_valueReturn = LLVMGetBasicBlockTerminator(bb_positive);
						ASSERT_EQ(LLVMGetFirstInstruction(bb_positive), ir_valueReturn);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_valueReturn), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_valueReturn, 0), LLVMGetParam(fn_positive, 0));

						const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
						ASSERT_NE(fn_main, nullptr);
						const LLVMBasicBlockRef bb_main = LLVMGetEntryBasicBlock(fn_main);
						const LLVMValueRef      ir_call = LLVMGetFirstInstruction(bb_main);
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_call), fn_positive);
						const LLVMValueRef ir_callReturn = LLVMGetBasicBlockTerminator(bb_main);
						ASSERT_EQ(LLVMGetNextInstruction(ir_call), ir_callReturn);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_callReturn), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_callReturn, 0), ir_call);
				}
		}

		TEST (BackendLowering, UnaryPlusPreservesSignedIntegerLiteralsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("fn<int> main() = +42;", { .sizeBits = u_bits }), 42u);
						expectReturn(checkProgram("fn<int> main() = +(-42);", { .sizeBits = u_bits }), 0xffffffd6u);
						expectReturn(checkProgram("fn<int> main() = +0;", { .sizeBits = u_bits }), 0u);
						expectReturn(checkProgram("fn<int> main() = +2147483647;", { .sizeBits = u_bits }), 0x7fffffffu);
						expectReturn(checkProgram("fn<int> main() = +(-2147483648);", { .sizeBits = u_bits }), 0x80000000u);
				}
		}

		TEST (BackendLowering, ComplementsAnIntegerOperandOnceOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = invert(-43);
fn<int> invert(final int value) = ~operand(value);
fn<int> operand(final int value) = value;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_invert = LLVMGetNamedFunction(lm_module.get(), "cloth.invert");
						ASSERT_NE(fn_invert, nullptr);
						const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_invert);
						const LLVMValueRef      ir_call  = LLVMGetFirstInstruction(bb_entry);
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_call), LLVMGetNamedFunction(lm_module.get(), "cloth.operand"));
						EXPECT_EQ(LLVMGetOperand(ir_call, 0), LLVMGetParam(fn_invert, 0));

						const LLVMValueRef ir_complement = LLVMGetNextInstruction(ir_call);
						ASSERT_NE(ir_complement, nullptr);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_complement), LLVMXor);
						const LLVMTypeRef ty_integer = LLVMInt32TypeInContext(LLVMGetModuleContext(lm_module.get()));
						EXPECT_EQ(LLVMTypeOf(ir_complement), ty_integer);
						EXPECT_EQ(LLVMGetOperand(ir_complement, 0), ir_call);
						EXPECT_EQ(LLVMGetOperand(ir_complement, 1), LLVMConstAllOnes(ty_integer));
						const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(bb_entry);
						ASSERT_EQ(LLVMGetNextInstruction(ir_complement), ir_return);
						ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
						EXPECT_EQ(LLVMGetOperand(ir_return, 0), ir_complement);
				}
		}

		TEST (BackendLowering, ComplementsIntegerLiteralsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("fn<int> main() = ~0;", { .sizeBits = u_bits }), 0xffffffffu);
						expectReturn(checkProgram("fn<int> main() = ~(-1);", { .sizeBits = u_bits }), 0u);
						expectReturn(checkProgram("fn<int> main() = ~2147483647;", { .sizeBits = u_bits }), 0x80000000u);
						expectReturn(checkProgram("fn<int> main() = ~(-2147483648);", { .sizeBits = u_bits }), 0x7fffffffu);
						expectReturn(checkProgram("fn<int> main() = ~~42;", { .sizeBits = u_bits }), 42u);
				}
		}

		void expectGuardedDivisionOperation (LLVMModuleRef module, const char *functionName, LLVMOpcode opcode) {
				SCOPED_TRACE(functionName);
				const LLVMValueRef fn_operation = LLVMGetNamedFunction(module, functionName);
				const LLVMValueRef fn_operand   = LLVMGetNamedFunction(module, "cloth.operand");
				ASSERT_NE(fn_operation, nullptr);
				ASSERT_NE(fn_operand, nullptr);
				const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_operation);
				const LLVMValueRef      ir_left  = LLVMGetFirstInstruction(bb_entry);
				ASSERT_NE(LLVMIsACallInst(ir_left), nullptr);
				EXPECT_EQ(LLVMGetCalledValue(ir_left), fn_operand);
				EXPECT_EQ(LLVMGetOperand(ir_left, 0), LLVMGetParam(fn_operation, 0));
				const LLVMValueRef ir_right = LLVMGetNextInstruction(ir_left);
				ASSERT_NE(LLVMIsACallInst(ir_right), nullptr);
				EXPECT_EQ(LLVMGetCalledValue(ir_right), fn_operand);
				EXPECT_EQ(LLVMGetOperand(ir_right, 0), LLVMGetParam(fn_operation, 1));

				const LLVMValueRef ir_branch = LLVMGetBasicBlockTerminator(bb_entry);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_branch), LLVMBr);
				ASSERT_EQ(LLVMGetNumSuccessors(ir_branch), 2u);
				const LLVMValueRef ir_zero = LLVMGetCondition(ir_branch);
				ASSERT_NE(LLVMIsAICmpInst(ir_zero), nullptr);
				EXPECT_EQ(LLVMGetICmpPredicate(ir_zero), LLVMIntEQ);
				EXPECT_EQ(LLVMGetOperand(ir_zero, 0), ir_right);
				EXPECT_TRUE(LLVMIsNull(LLVMGetOperand(ir_zero, 1)));
				const LLVMBasicBlockRef bb_zero  = LLVMGetSuccessor(ir_branch, 0);
				const LLVMValueRef      ir_error = LLVMGetFirstInstruction(bb_zero);
				ASSERT_NE(LLVMIsACallInst(ir_error), nullptr);
				EXPECT_EQ(LLVMGetCalledValue(ir_error), LLVMGetNamedFunction(module, "cloth_rt_divide_by_zero"));
				EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(bb_zero)), LLVMUnreachable);

				const LLVMValueRef ir_overflow = LLVMGetBasicBlockTerminator(LLVMGetSuccessor(ir_branch, 1));
				ASSERT_EQ(LLVMGetNumSuccessors(ir_overflow), 2u);
				const LLVMBasicBlockRef bb_overflow     = LLVMGetSuccessor(ir_overflow, 0);
				const LLVMValueRef      ir_overflowCall = LLVMGetFirstInstruction(bb_overflow);
				ASSERT_NE(LLVMIsACallInst(ir_overflowCall), nullptr);
				EXPECT_EQ(LLVMGetCalledValue(ir_overflowCall), LLVMGetNamedFunction(module, "cloth_rt_signed_division_overflow"));
				EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(bb_overflow)), LLVMUnreachable);

				const LLVMBasicBlockRef bb_valid  = LLVMGetSuccessor(ir_overflow, 1);
				const LLVMValueRef      ir_return = LLVMGetBasicBlockTerminator(bb_valid);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_return), LLVMRet);
				const LLVMValueRef ir_result = LLVMGetOperand(ir_return, 0);
				ASSERT_NE(LLVMIsABinaryOperator(ir_result), nullptr);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_result), opcode);
				EXPECT_EQ(LLVMGetInstructionParent(ir_result), bb_valid);
				EXPECT_EQ(LLVMTypeOf(ir_result), LLVMInt32TypeInContext(LLVMGetModuleContext(module)));
				EXPECT_EQ(LLVMGetOperand(ir_result, 0), ir_left);
				EXPECT_EQ(LLVMGetOperand(ir_result, 1), ir_right);
				if (opcode == LLVMSDiv) {
						EXPECT_FALSE(LLVMGetExact(ir_result));
				}
		}

		TEST (BackendLowering, GuardsSignedDivisionAndRemainderAfterEvaluatingBothOperandsOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = remainder(divide(284, 2), 100);
fn<int> divide(final int left, final int right) = operand(left) / operand(right);
fn<int> remainder(final int left, final int right) = operand(left) % operand(right);
fn<int> operand(final int value) = value;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						expectGuardedDivisionOperation(lm_module.get(), "cloth.divide", LLVMSDiv);
						expectGuardedDivisionOperation(lm_module.get(), "cloth.remainder", LLVMSRem);
				}
		}

		TEST (BackendLowering, GuardsWideUnsignedDivisorsWithANonReturningRuntimeCall) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = remainder(84, 2) -> int;
fn<unsigned int<97>> remainder(final unsigned int<97> n, final unsigned int<97> d) = n % d;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMModuleRef mod_module = lm_module.get();
						const LLVMValueRef  fn_failure = LLVMGetNamedFunction(mod_module, "cloth_rt_divide_by_zero");
						ASSERT_NE(fn_failure, nullptr);
						EXPECT_TRUE(LLVMIsDeclaration(fn_failure));
						EXPECT_EQ(LLVMGetLinkage(fn_failure), LLVMExternalLinkage);
						EXPECT_EQ(LLVMGetFunctionCallConv(fn_failure), LLVMCCallConv);
						const LLVMTypeRef ty_failure = LLVMGlobalGetValueType(fn_failure);
						EXPECT_EQ(LLVMGetTypeKind(LLVMGetReturnType(ty_failure)), LLVMVoidTypeKind);
						EXPECT_EQ(LLVMCountParamTypes(ty_failure), 0u);
						EXPECT_FALSE(LLVMIsFunctionVarArg(ty_failure));
						constexpr std::string_view sv_noReturn = "noreturn";
						const unsigned             u_attribute = LLVMGetEnumAttributeKindForName(sv_noReturn.data(), sv_noReturn.size());
						EXPECT_NE(LLVMGetEnumAttributeAtIndex(fn_failure, LLVMAttributeFunctionIndex, u_attribute), nullptr);
						EXPECT_EQ(LLVMGetNamedFunction(mod_module, "cloth_rt_signed_division_overflow"), nullptr);

						const LLVMValueRef fn_remainder = LLVMGetNamedFunction(mod_module, "cloth.remainder");
						ASSERT_NE(fn_remainder, nullptr);
						const LLVMValueRef ir_guard = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_remainder));
						ASSERT_EQ(LLVMGetNumSuccessors(ir_guard), 2u);
						const LLVMValueRef ir_zero = LLVMGetCondition(ir_guard);
						ASSERT_NE(LLVMIsAICmpInst(ir_zero), nullptr);
						EXPECT_EQ(LLVMGetICmpPredicate(ir_zero), LLVMIntEQ);
						EXPECT_EQ(LLVMGetOperand(ir_zero, 0), LLVMGetParam(fn_remainder, 1));
						EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(ir_zero, 1))), 97u);
						EXPECT_TRUE(LLVMIsNull(LLVMGetOperand(ir_zero, 1)));
						const LLVMValueRef ir_call = LLVMGetFirstInstruction(LLVMGetSuccessor(ir_guard, 0));
						ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
						EXPECT_EQ(LLVMGetCalledValue(ir_call), fn_failure);
						EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetFirstInstruction(LLVMGetSuccessor(ir_guard, 1))), LLVMURem);
				}
		}

		TEST (BackendLowering, GuardsFloatToIntegerCastsBeforeConvertingAtTheTargetWidth) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("pub fn<int> main() = 42.75 -> int;", { .sizeBits = u_bits }), 42u);
						const backend::LoweredModule lm_module(checkProgram(R"(pub fn<int> main() = (asSigned(42.75) -> int) + (asUnsigned(0.5) -> int);
fn<isize> asSigned(final float<64> value) = value -> isize;
fn<usize> asUnsigned(final float<64> value) = value -> usize;
)",
						                                                    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						const LLVMValueRef fn_error = LLVMGetNamedFunction(lm_module.get(), "cloth_rt_invalid_float_to_integer");
						ASSERT_NE(fn_error, nullptr);
						constexpr std::string_view sv_noReturn = "noreturn";
						const unsigned             u_attribute = LLVMGetEnumAttributeKindForName(sv_noReturn.data(), sv_noReturn.size());
						EXPECT_NE(LLVMGetEnumAttributeAtIndex(fn_error, LLVMAttributeFunctionIndex, u_attribute), nullptr);
						for (const bool b_unsigned : { false, true }) {
								const char *s_name = b_unsigned ? "cloth.asUnsigned" : "cloth.asSigned";
								SCOPED_TRACE(s_name);
								const LLVMValueRef fn_cast = LLVMGetNamedFunction(lm_module.get(), s_name);
								ASSERT_NE(fn_cast, nullptr);
								const LLVMValueRef ir_guard = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_cast));
								ASSERT_EQ(LLVMGetNumSuccessors(ir_guard), 2u);
								const LLVMBasicBlockRef bb_error = LLVMGetSuccessor(ir_guard, 0);
								const LLVMValueRef      ir_error = LLVMGetFirstInstruction(bb_error);
								ASSERT_NE(LLVMIsACallInst(ir_error), nullptr);
								EXPECT_EQ(LLVMGetCalledValue(ir_error), fn_error);
								EXPECT_EQ(LLVMGetInstructionOpcode(LLVMGetBasicBlockTerminator(bb_error)), LLVMUnreachable);
								const LLVMValueRef ir_cast = LLVMGetFirstInstruction(LLVMGetSuccessor(ir_guard, 1));
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_cast), b_unsigned ? LLVMFPToUI : LLVMFPToSI);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_cast)), u_bits);
								EXPECT_EQ(LLVMGetOperand(ir_cast, 0), LLVMGetParam(fn_cast, 0));
						}
				}
		}

		TEST (BackendLowering, TruncatesSignedQuotientsTowardZeroOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("fn<int> main() = 85 / 2;", { .sizeBits = u_bits }), 42u);
						expectReturn(checkProgram("fn<int> main() = (0 - 85) / 2;", { .sizeBits = u_bits }), 0xffffffd6u);
						expectReturn(checkProgram("fn<int> main() = 85 / (0 - 2);", { .sizeBits = u_bits }), 0xffffffd6u);
						expectReturn(checkProgram("fn<int> main() = (0 - 85) / (0 - 2);", { .sizeBits = u_bits }), 42u);
						expectReturn(checkProgram("fn<int> main() = (2147483647 + 1) / 1;", { .sizeBits = u_bits }), 0x80000000u);
				}
		}

		TEST (BackendLowering, SignedRemaindersHaveTheSignOfTheDividendOnBothTargetWidths) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						expectReturn(checkProgram("fn<int> main() = 142 % 100;", { .sizeBits = u_bits }), 42u);
						expectReturn(checkProgram("fn<int> main() = (0 - 142) % 100;", { .sizeBits = u_bits }), 0xffffffd6u);
						expectReturn(checkProgram("fn<int> main() = 142 % (0 - 100);", { .sizeBits = u_bits }), 42u);
						expectReturn(checkProgram("fn<int> main() = (0 - 142) % (0 - 100);", { .sizeBits = u_bits }), 0xffffffd6u);
						expectReturn(checkProgram("fn<int> main() = 142 % (0 - 1);", { .sizeBits = u_bits }), 0u);
						expectReturn(checkProgram("fn<int> main() = (2147483647 + 1) % 3;", { .sizeBits = u_bits }), 0xfffffffeu);
				}
		}

		void expectBinaryCallOrder (const std::string &entry, LLVMOpcode opcode) {
				SCOPED_TRACE(entry);
				const backend::LoweredModule lm_module(checkProgram(entry + "\nfn<int> first() = 44;\nfn<int> second() = 2;"));
				ASSERT_NO_THROW(lm_module.verify());
				const LLVMValueRef      fn_main  = LLVMGetNamedFunction(lm_module.get(), "main");
				const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_main);
				const LLVMValueRef      ir_left  = LLVMGetFirstInstruction(bb_entry);
				ASSERT_NE(LLVMIsACallInst(ir_left), nullptr);
				EXPECT_EQ(LLVMGetCalledValue(ir_left), LLVMGetNamedFunction(lm_module.get(), "cloth.first"));
				const LLVMValueRef ir_right = LLVMGetNextInstruction(ir_left);
				ASSERT_NE(LLVMIsACallInst(ir_right), nullptr);
				EXPECT_EQ(LLVMGetCalledValue(ir_right), LLVMGetNamedFunction(lm_module.get(), "cloth.second"));
				const LLVMValueRef ir_result = LLVMGetNextInstruction(ir_right);
				ASSERT_NE(LLVMIsABinaryOperator(ir_result), nullptr);
				ASSERT_EQ(LLVMGetInstructionOpcode(ir_result), opcode);
				EXPECT_EQ(LLVMGetOperand(ir_result, 0), ir_left);
				EXPECT_EQ(LLVMGetOperand(ir_result, 1), ir_right);
				const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(bb_entry);
				EXPECT_EQ(LLVMGetNextInstruction(ir_result), ir_return);
				EXPECT_EQ(LLVMGetOperand(ir_return, 0), ir_result);
		}

		TEST (BackendLowering, EvaluatesArithmeticOperandsOnceInSourceOrder) {
				expectBinaryCallOrder("fn<int> main() = first() + second();", LLVMAdd);
				expectBinaryCallOrder("fn<int> main() = first() - second();", LLVMSub);
				expectBinaryCallOrder("fn<int> main() = first() * second();", LLVMMul);
		}

		TEST (BackendLowering, UsesTheCheckedSignednessAndEmitsWrappingArithmetic) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						const backend::LoweredModule lm_module(checkProgram(
						    R"(pub fn<int> main() = (if (signedLess(-1, 1)) 1 else 0) + (if (unsignedLess(4095, 1)) 1 else 0) + (sum(4095, 2) -> int) + (product(-2, 3) -> int);
fn<bool> signedLess(final int<12> left, final int<12> right) = left < right;
fn<bool> unsignedLess(final unsigned int<12> left, final unsigned int<12> right) = left < right;
fn<unsigned int<12>> sum(final unsigned int<12> left, final unsigned int<12> right) = left + right;
fn<int<97>> product(final int<97> left, final int<97> right) = left * right;
)",
						    { .sizeBits = u_bits }));
						ASSERT_NO_THROW(lm_module.verify());
						for (const std::pair<const char *, LLVMIntPredicate> &comparison :
						     { std::pair{ "cloth.signedLess", LLVMIntSLT }, std::pair{ "cloth.unsignedLess", LLVMIntULT } }) {
								const LLVMValueRef fn_compare = LLVMGetNamedFunction(lm_module.get(), comparison.first);
								ASSERT_NE(fn_compare, nullptr);
								const LLVMValueRef ir_compare = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_compare));
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_compare), LLVMICmp);
								EXPECT_EQ(LLVMGetICmpPredicate(ir_compare), comparison.second);
								EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(ir_compare, 0))), 12u);
						}
						for (const std::pair<const char *, LLVMOpcode> &operation : { std::pair{ "cloth.sum", LLVMAdd }, std::pair{ "cloth.product", LLVMMul } }) {
								const LLVMValueRef fn_operation = LLVMGetNamedFunction(lm_module.get(), operation.first);
								ASSERT_NE(fn_operation, nullptr);
								const LLVMValueRef ir_result = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_operation));
								ASSERT_EQ(LLVMGetInstructionOpcode(ir_result), operation.second);
								EXPECT_FALSE(LLVMGetNSW(ir_result));
								EXPECT_FALSE(LLVMGetNUW(ir_result));
						}
				}
		}

		TEST (BackendLowering, PreservesPrimitiveWidthsAndTruthAtTheBoundaries) {
				for (const unsigned u_bits : nativeTargetWidths) {
						SCOPED_TRACE(u_bits);
						for (const auto &[body, expected] : {
						         std::pair{ "{ bool b := 0; return b; }", false },
						         { "= false == 1;", false },
						         { "= true == -2;", true },
						         { "= int<65536>::max + 1 == int<65536>::min;", true },
						         { "= unsigned int<1>::max + 1 == 0;", true },
						     }) {
								SCOPED_TRACE(body);
								const auto                   source = std::string("fn<int> main() = if (truth()) 1 else 0; fn<bool> truth() ") + body;
								const backend::LoweredModule module(checkProgram(source, { .sizeBits = u_bits }));
								ASSERT_NO_THROW(module.verify());
								const auto truth = LLVMGetNamedFunction(module.get(), "cloth.truth");
								ASSERT_NE(truth, nullptr);
								const auto ret = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(truth));
								ASSERT_EQ(LLVMGetInstructionOpcode(ret), LLVMRet);
								const auto value = LLVMGetOperand(ret, 0);
								ASSERT_NE(LLVMIsAConstantInt(value), nullptr);
								EXPECT_EQ(LLVMConstIntGetZExtValue(value), expected);
						}
						expectReturn(checkProgram("fn<int> main() = isize::size -> int;", { .sizeBits = u_bits }), u_bits / 8);
						expectReturn(checkProgram("fn<int> main() = ((-1 -> int<12>) -> int<40>) -> int;", { .sizeBits = u_bits }), 0xffffffffu);
						expectReturn(checkProgram("fn<int> main() = ((-1 -> unsigned int<12>) -> int<40>) -> int;", { .sizeBits = u_bits }), 4095);
				}
		}

		TEST (BackendLowering, EmitsDirectOperatorsAndWidthSelectedOperands) {
				const std::string s_declarations = R"(
typedef<class> Item(int seed) {
    pub Item() : (0) {}
    pub operator +() -> int = 7;
    pub operator -() -> int = 7;
    pub operator ~() -> int = 7;
    pub operator<int> ->() = 7;
    pub operator ==(Item other) = true;
    pub operator +(int n) -> int = n;
    pub operator -(int n) -> int = n;
    pub operator *(int n) -> int = n;
    pub operator /(int n) -> int = n;
    pub operator %(int n) -> int = n;
}
typedef<class> Gauge(int seed) {
    pub Gauge() : (0) {}
    pub operator<int<auto>> +() -> int<auto> = 2;
    pub operator<int<auto>> -() -> int<auto> = 2;
    pub operator<int<auto>> *() -> int<auto> = 2;
    pub operator<int<auto>> /() -> int<auto> = 2;
    pub operator<int<auto>> %() -> int<auto> = 2;
})";
				for (const std::string s_expression :
				     { "+Item::new()", "-Item::new()", "~Item::new()", "Item::new() + 2", "Item::new() - 2", "Item::new() * 2", "Item::new() / 2", "Item::new() % 2",
				       "40 + Gauge::new()", "Gauge::new() - 2", "6 * Gauge::new()", "84 / Gauge::new()", "142 % Gauge::new()" }) {
						SCOPED_TRACE(s_expression);
						ASSERT_NO_THROW(backend::LoweredModule(checkProgram("fn<int> main() = " + s_expression + ";" + s_declarations)).verify());
				}
				ASSERT_NO_THROW(backend::LoweredModule(checkProgram("fn<int> main() = Item::new() -> int;" + s_declarations)).verify());
				ASSERT_NO_THROW(backend::LoweredModule(checkProgram("fn<int> main() = if (Item::new() == Item::new()) 1 else 0;" + s_declarations)).verify());
				const cloth::CheckedProgram cursor = checkProgram(R"(typedef<struct> Cursor { pub int at; pub operator +(int step) -> Cursor = {at + step}; }
fn<int> main() { Cursor[1] a = [{7}]; a[0] += 2; return a[0].at; })");
				ASSERT_NO_THROW(backend::LoweredModule(cursor).verify());
		}

}
