// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>

#include <algorithm>
#include <cloth/abi.h>
#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <vector>

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>

namespace {

	using backend::test::checkProgram;
	using backend::test::nativeTargetWidths;

	cloth::CheckedProgram checkConsoleProgram (const std::string &source, cloth::TargetLayout layout = {}) {
		return checkProgram("using std::console;\nusing namespace std;\n" + source, layout, cloth::ProgramKind::Executable, backend::test::STANDARD_LIBRARY);
	}

	TEST (BackendLowering, CallsALaterPrivateFunctionOnBothTargetWidths) {
		for (const unsigned u_bits : nativeTargetWidths) {
			SCOPED_TRACE(u_bits);
			const backend::LoweredModule lm_module(checkConsoleProgram(R"(pub fn<int> main() { return identity(42); }
fn<int> identity(bool value) { println(1); return 7; }
fn<int> identity(int value) = value;
)",
			                                                           { .sizeBits = u_bits }));
			ASSERT_NO_THROW(lm_module.verify());
			const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
			ASSERT_NE(fn_main, nullptr);
			const LLVMValueRef fn_identity = LLVMGetNextFunction(fn_main);
			ASSERT_NE(fn_identity, nullptr);
			EXPECT_EQ(LLVMGetNextFunction(fn_identity), nullptr);
			EXPECT_EQ(LLVMGetLinkage(fn_identity), LLVMInternalLinkage);
			ASSERT_EQ(LLVMCountParams(fn_identity), 1u);
			const LLVMTypeRef ty_integer = LLVMInt32TypeInContext(LLVMGetModuleContext(lm_module.get()));
			EXPECT_EQ(LLVMTypeOf(LLVMGetParam(fn_identity, 0)), ty_integer);
			EXPECT_EQ(LLVMGetReturnType(LLVMGlobalGetValueType(fn_identity)), ty_integer);
			const LLVMValueRef ir_ret = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_main));
			ASSERT_NE(ir_ret, nullptr);
			const LLVMValueRef ir_call = LLVMGetOperand(ir_ret, 0);
			ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
			EXPECT_EQ(LLVMGetCalledValue(ir_call), fn_identity);
			ASSERT_EQ(LLVMGetNumArgOperands(ir_call), 1u);
			const LLVMValueRef ir_argument = LLVMGetOperand(ir_call, 0);
			ASSERT_NE(LLVMIsAConstantInt(ir_argument), nullptr);
			EXPECT_EQ(LLVMConstIntGetZExtValue(ir_argument), 42u);
		}
	}

	TEST (BackendLowering, EmitsOnlyTheOperandsReachedBeforeAReturn) {
		for (const unsigned u_bits : nativeTargetWidths) {
			SCOPED_TRACE(u_bits);
			const backend::LoweredModule lm_module(checkConsoleProgram(R"(pub fn<int> main() = (first() / (if (true) { return 42; } else 0)) + skipped();
fn<int> first() = 7;
fn<int> skipped() { println(1); return 0; }
)",
			                                                           { .sizeBits = u_bits }));
			ASSERT_NO_THROW(lm_module.verify());
			EXPECT_NE(LLVMGetNamedFunction(lm_module.get(), "cloth.first"), nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth.skipped"), nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth_rt_divide_by_zero"), nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth_rt_signed_division_overflow"), nullptr);
		}
	}

	TEST (BackendLowering, CallsAPrivateVoidHelperBeforeReturningOnBothTargetWidths) {
		for (const unsigned u_bits : nativeTargetWidths) {
			SCOPED_TRACE(u_bits);
			const backend::LoweredModule lm_module(checkProgram("pub fn<int> main() { touch(); return 42; }\nfn<void> touch() {}", { .sizeBits = u_bits }));
			ASSERT_NO_THROW(lm_module.verify());
			const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
			ASSERT_NE(fn_main, nullptr);
			const LLVMBasicBlockRef bb_main = LLVMGetEntryBasicBlock(fn_main);
			const LLVMValueRef      ir_call = LLVMGetFirstInstruction(bb_main);
			ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
			EXPECT_EQ(LLVMGetNumArgOperands(ir_call), 0u);
			const LLVMValueRef ir_ret = LLVMGetBasicBlockTerminator(bb_main);
			ASSERT_NE(ir_ret, nullptr);
			EXPECT_EQ(LLVMGetNextInstruction(ir_call), ir_ret);
			ASSERT_EQ(LLVMGetInstructionOpcode(ir_ret), LLVMRet);
			ASSERT_EQ(LLVMGetNumOperands(ir_ret), 1);
			const LLVMValueRef ir_answer = LLVMGetOperand(ir_ret, 0);
			ASSERT_NE(LLVMIsAConstantInt(ir_answer), nullptr);
			EXPECT_EQ(LLVMConstIntGetZExtValue(ir_answer), 42u);

			const LLVMValueRef fn_touch = LLVMGetCalledValue(ir_call);
			EXPECT_EQ(LLVMGetLinkage(fn_touch), LLVMInternalLinkage);
			const LLVMTypeRef ty_void = LLVMVoidTypeInContext(LLVMGetModuleContext(lm_module.get()));
			EXPECT_EQ(LLVMTypeOf(ir_call), ty_void);
			EXPECT_EQ(LLVMGetReturnType(LLVMGlobalGetValueType(fn_touch)), ty_void);
			ASSERT_EQ(LLVMCountBasicBlocks(fn_touch), 1u);
			const LLVMBasicBlockRef bb_helper  = LLVMGetEntryBasicBlock(fn_touch);
			const LLVMValueRef      ir_voidRet = LLVMGetBasicBlockTerminator(bb_helper);
			ASSERT_NE(ir_voidRet, nullptr);
			EXPECT_EQ(LLVMGetFirstInstruction(bb_helper), ir_voidRet);
			ASSERT_EQ(LLVMGetInstructionOpcode(ir_voidRet), LLVMRet);
			EXPECT_EQ(LLVMGetNumOperands(ir_voidRet), 0);
		}
	}

	TEST (BackendLowering, LibraryPrintlnWritesThroughTheTextIntrinsicOnBothTargetWidths) {
		for (const unsigned bits : nativeTargetWidths) {
			SCOPED_TRACE(bits);
			const backend::LoweredModule module(checkConsoleProgram("pub fn<int> main() { println(1); echo(2); return 42; }\n"
			                                                        "fn echo(int value) = println(value);",
			                                                        { .sizeBits = bits }));
			ASSERT_NO_THROW(module.verify());
			const LLVMValueRef write = LLVMGetNamedFunction(module.get(), CLOTH_RT_SYMBOL(text_write));
			ASSERT_NE(write, nullptr);
			EXPECT_TRUE(LLVMIsDeclaration(write));
			const LLVMTypeRef signature = LLVMGlobalGetValueType(write);
			ASSERT_EQ(LLVMCountParamTypes(signature), 2u);
			EXPECT_EQ(LLVMGetTypeKind(LLVMTypeOf(LLVMGetParam(write, 0))), LLVMPointerTypeKind);
			EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetParam(write, 1))), 8u);
		}
	}

	TEST (BackendLowering, OmitsThePrintRuntimeForLocalAndUnreachedCalls) {
		const backend::LoweredModule local(checkProgram("fn<int> main() = println(1);\nfn<int> println(int value) = value + 41;"));
		const backend::LoweredModule unreached(checkConsoleProgram("fn<int> main() { println(if (true) { return 42; } else 1); }"));
		for (const auto *module : { &local, &unreached }) {
			ASSERT_NO_THROW(module->verify());
			EXPECT_EQ(LLVMGetNamedFunction(module->get(), CLOTH_RT_SYMBOL(text_write)), nullptr);
		}
	}

	TEST (BackendLowering, PassesTheCheckedInt32StatusToANonReturningExitOnBothTargetWidths) {
		for (const unsigned u_bits : nativeTargetWidths) {
			SCOPED_TRACE(u_bits);
			const backend::LoweredModule lm_module(checkProgram(R"(using std::system;
pub fn<int> main() = stop(7);
fn<int> stop(final unsigned int<97> status) = std::exit(status);
)",
			                                                    { .sizeBits = u_bits }, cloth::ProgramKind::Executable, backend::test::STANDARD_LIBRARY));
			ASSERT_NO_THROW(lm_module.verify());
			const LLVMModuleRef mod_module = lm_module.get();
			const LLVMValueRef  fn_exit    = LLVMGetNamedFunction(mod_module, "cloth_rt_exit");
			ASSERT_NE(fn_exit, nullptr);
			EXPECT_TRUE(LLVMIsDeclaration(fn_exit));
			EXPECT_EQ(LLVMGetLinkage(fn_exit), LLVMExternalLinkage);
			EXPECT_EQ(LLVMGetFunctionCallConv(fn_exit), LLVMCCallConv);
			const LLVMTypeRef ty_function = LLVMGlobalGetValueType(fn_exit);
			ASSERT_EQ(LLVMCountParamTypes(ty_function), 1u);
			EXPECT_FALSE(LLVMIsFunctionVarArg(ty_function));
			const LLVMTypeRef ty_status = LLVMInt32TypeInContext(LLVMGetModuleContext(mod_module));
			EXPECT_EQ(LLVMTypeOf(LLVMGetParam(fn_exit, 0)), ty_status);
			EXPECT_EQ(LLVMGetTypeKind(LLVMGetReturnType(ty_function)), LLVMVoidTypeKind);
			constexpr std::string_view sv_noReturn = "noreturn";
			const unsigned             u_attribute = LLVMGetEnumAttributeKindForName(sv_noReturn.data(), sv_noReturn.size());
			EXPECT_NE(LLVMGetEnumAttributeAtIndex(fn_exit, LLVMAttributeFunctionIndex, u_attribute), nullptr);

			const LLVMValueRef fn_stop = LLVMGetNamedFunction(mod_module, "cloth.stop");
			ASSERT_NE(fn_stop, nullptr);
			const LLVMBasicBlockRef bb_entry  = LLVMGetEntryBasicBlock(fn_stop);
			const LLVMValueRef      ir_status = LLVMGetFirstInstruction(bb_entry);
			ASSERT_EQ(LLVMGetInstructionOpcode(ir_status), LLVMTrunc);
			EXPECT_EQ(LLVMGetOperand(ir_status, 0), LLVMGetParam(fn_stop, 0));
			EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(ir_status)), u_bits);
			const LLVMValueRef ir_end = LLVMGetBasicBlockTerminator(bb_entry);
			ASSERT_EQ(LLVMGetInstructionOpcode(ir_end), LLVMUnreachable);
			const LLVMValueRef ir_call = LLVMGetPreviousInstruction(ir_end);
			ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
			const LLVMValueRef wrapper = LLVMGetCalledValue(ir_call);
			EXPECT_EQ(LLVMGetOperand(ir_call, 0), ir_status);
			const auto report = LLVMGetPreviousInstruction(ir_call);
			ASSERT_NE(LLVMIsACallInst(report), nullptr);
			EXPECT_EQ(LLVMGetCalledValue(report), LLVMGetNamedFunction(mod_module, CLOTH_RT_SYMBOL(report_exit_at)));
			EXPECT_EQ(LLVMTypeOf(LLVMGetOperand(report, 0)), ty_status);
			EXPECT_EQ(LLVMGetIntTypeWidth(LLVMTypeOf(LLVMGetOperand(report, 4))), u_bits);
			EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetOperand(report, 5)), 3u);
			const auto end = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(wrapper));
			EXPECT_EQ(LLVMGetInstructionOpcode(end), LLVMUnreachable);
			const auto runtimeCall = LLVMGetPreviousInstruction(end);
			ASSERT_NE(LLVMIsACallInst(runtimeCall), nullptr);
			EXPECT_EQ(LLVMGetCalledValue(runtimeCall), fn_exit);
			EXPECT_EQ(LLVMTypeOf(LLVMGetOperand(runtimeCall, 0)), ty_status);
		}
	}

	TEST (BackendLowering, PassesTheUtf8ByteSpanToANonReturningExitOnBothTargetWidths) {
		for (const unsigned u_bits : nativeTargetWidths) {
			SCOPED_TRACE(u_bits);
			const backend::LoweredModule lm_module(checkProgram(R"(using std::system; fn<int> main() = std::exit(7, "é\0😀");)", { .sizeBits = u_bits },
			                                                    cloth::ProgramKind::Executable, backend::test::STANDARD_LIBRARY));
			ASSERT_NO_THROW(lm_module.verify());
			const LLVMModuleRef  mod_module  = lm_module.get();
			const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
			const LLVMValueRef   fn_exit     = LLVMGetNamedFunction(mod_module, "cloth_rt_exit_message");
			ASSERT_NE(fn_exit, nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(mod_module, "cloth_rt_exit"), nullptr);
			EXPECT_EQ(LLVMGetFunctionCallConv(fn_exit), LLVMCCallConv);
			const LLVMTypeRef ty_function = LLVMGlobalGetValueType(fn_exit);
			ASSERT_EQ(LLVMCountParamTypes(ty_function), 3u);
			EXPECT_FALSE(LLVMIsFunctionVarArg(ty_function));
			EXPECT_EQ(LLVMGetReturnType(ty_function), LLVMVoidTypeInContext(ctx_context));
			EXPECT_EQ(LLVMTypeOf(LLVMGetParam(fn_exit, 0)), LLVMInt32TypeInContext(ctx_context));
			EXPECT_EQ(LLVMTypeOf(LLVMGetParam(fn_exit, 1)), LLVMPointerTypeInContext(ctx_context, 0));
			EXPECT_EQ(LLVMTypeOf(LLVMGetParam(fn_exit, 2)), LLVMIntTypeInContext(ctx_context, u_bits));
			constexpr std::string_view sv_noReturn = "noreturn";
			const unsigned             u_attribute = LLVMGetEnumAttributeKindForName(sv_noReturn.data(), sv_noReturn.size());
			EXPECT_NE(LLVMGetEnumAttributeAtIndex(fn_exit, LLVMAttributeFunctionIndex, u_attribute), nullptr);

			const auto mainEnd = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(LLVMGetNamedFunction(mod_module, "main")));
			EXPECT_EQ(LLVMGetInstructionOpcode(mainEnd), LLVMUnreachable);
			const auto call = LLVMGetPreviousInstruction(mainEnd);
			ASSERT_NE(LLVMIsACallInst(call), nullptr);
			EXPECT_EQ(LLVMConstIntGetZExtValue(LLVMGetOperand(call, 0)), 7u);
			const auto end = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(LLVMGetCalledValue(call)));
			EXPECT_EQ(LLVMGetInstructionOpcode(end), LLVMUnreachable);
			const auto runtimeCall = LLVMGetPreviousInstruction(end);
			ASSERT_NE(LLVMIsACallInst(runtimeCall), nullptr);
			EXPECT_EQ(LLVMGetCalledValue(runtimeCall), fn_exit);
		}
	}

	TEST (BackendLowering, OmitsTheExitRuntimeWhenAnArgumentReturnsFromTheFunction) {
		for (const char *s_source : { R"(fn<int> main() = exit(if (true) { return 42; } else { return 7; }, "unreached");)",
		                              R"(fn<int> main() = exit(7, if (true) { return 42; } else { return 7; });)" }) {
			SCOPED_TRACE(s_source);
			const backend::LoweredModule lm_module(checkProgram(std::string("using std::system; using namespace std;\n") + s_source, {},
			                                                    cloth::ProgramKind::Executable, backend::test::STANDARD_LIBRARY));
			ASSERT_NO_THROW(lm_module.verify());
			EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth_rt_exit"), nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), "cloth_rt_exit_message"), nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(lm_module.get(), CLOTH_RT_SYMBOL(report_exit_at)), nullptr);
			EXPECT_EQ(LLVMGetFirstGlobal(lm_module.get()), nullptr);
		}
	}

	TEST (BackendLowering, EvaluatesForwardedVoidCallsAndDiscardedIntegerCalls) {
		const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() { relay(7); return 42; }
fn<void> relay(final int n) = middle(n);
fn middle(final int n) { return finish(n); }
fn<void> finish(final int n) { identity(n); return; }
fn<int> identity(final int n) = n;
)"));
		ASSERT_NO_THROW(lm_module.verify());
		const LLVMValueRef fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
		ASSERT_NE(fn_main, nullptr);
		const LLVMValueRef ir_entryCall = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(fn_main));
		ASSERT_NE(LLVMIsACallInst(ir_entryCall), nullptr);
		LLVMValueRef fn_helper = LLVMGetCalledValue(ir_entryCall);
		for (const char *s_name : { "cloth.relay", "cloth.middle", "cloth.finish" }) {
			SCOPED_TRACE(s_name);
			ASSERT_EQ(fn_helper, LLVMGetNamedFunction(lm_module.get(), s_name));
			const LLVMBasicBlockRef bb_helper = LLVMGetEntryBasicBlock(fn_helper);
			const LLVMValueRef      ir_call   = LLVMGetFirstInstruction(bb_helper);
			ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
			ASSERT_EQ(LLVMGetNumArgOperands(ir_call), 1u);
			EXPECT_EQ(LLVMGetOperand(ir_call, 0), LLVMGetParam(fn_helper, 0));
			const LLVMValueRef ir_ret = LLVMGetBasicBlockTerminator(bb_helper);
			ASSERT_NE(ir_ret, nullptr);
			EXPECT_EQ(LLVMGetNextInstruction(ir_call), ir_ret);
			ASSERT_EQ(LLVMGetInstructionOpcode(ir_ret), LLVMRet);
			EXPECT_EQ(LLVMGetNumOperands(ir_ret), 0);
			fn_helper = LLVMGetCalledValue(ir_call);
		}
		EXPECT_EQ(fn_helper, LLVMGetNamedFunction(lm_module.get(), "cloth.identity"));
	}

	TEST (BackendLowering, UsesTheCalleeSelectedByTheFrontend) {
		cloth::CheckedProgram cp_program =
		    checkConsoleProgram("fn<int> main() = written(42);\nfn<int> written(int x) { println(1); return x; }\nfn<int> selected(int x) = 7;");
		const cloth::SymbolScope &ss_globals   = cp_program.units.front()->getGlobals();
		const cloth::Symbol      &sym_written  = ss_globals.at("written").front();
		const cloth::Symbol      &sym_selected = ss_globals.at("selected").front();
		for (cloth::ExpressionFacts::value_type &ef_expression : cp_program.expressions) {
			if (ef_expression.second.symbol == &sym_written) ef_expression.second.symbol = &sym_selected;
		}
		const backend::LoweredModule lm_module(cp_program);
		ASSERT_NO_THROW(lm_module.verify());
		const LLVMValueRef fn_main   = LLVMGetNamedFunction(lm_module.get(), "main");
		const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_main));
		const LLVMValueRef ir_call   = LLVMGetOperand(ir_return, 0);
		ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
		const LLVMValueRef fn_selected = LLVMGetCalledValue(ir_call);
		const LLVMValueRef ir_value    = LLVMGetOperand(LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_selected)), 0);
		ASSERT_NE(LLVMIsAConstantInt(ir_value), nullptr);
		EXPECT_EQ(LLVMConstIntGetZExtValue(ir_value), 7u);
	}

	TEST (BackendLowering, EvaluatesNamedArgumentsInSourceOrderAndPassesThemInParameterOrder) {
		const backend::LoweredModule lm_module(checkProgram(R"(fn<int> main() = choose(last = identity(7), first = identity(42));
fn<int> choose(int first, int last) = first;
fn<int> identity(int value) = value;
)"));
		ASSERT_NO_THROW(lm_module.verify());
		const LLVMValueRef      fn_main  = LLVMGetNamedFunction(lm_module.get(), "main");
		const LLVMBasicBlockRef bb_entry = LLVMGetEntryBasicBlock(fn_main);
		const LLVMValueRef      ir_first = LLVMGetFirstInstruction(bb_entry);
		ASSERT_NE(LLVMIsACallInst(ir_first), nullptr);
		const LLVMValueRef ir_second = LLVMGetNextInstruction(ir_first);
		ASSERT_NE(LLVMIsACallInst(ir_second), nullptr);
		EXPECT_EQ(LLVMGetCalledValue(ir_first), LLVMGetCalledValue(ir_second));
		const LLVMValueRef ir_seven    = LLVMGetOperand(ir_first, 0);
		const LLVMValueRef ir_fortyTwo = LLVMGetOperand(ir_second, 0);
		ASSERT_NE(LLVMIsAConstantInt(ir_seven), nullptr);
		ASSERT_NE(LLVMIsAConstantInt(ir_fortyTwo), nullptr);
		EXPECT_EQ(LLVMConstIntGetZExtValue(ir_seven), 7u);
		EXPECT_EQ(LLVMConstIntGetZExtValue(ir_fortyTwo), 42u);
		const LLVMValueRef ir_choose = LLVMGetOperand(LLVMGetBasicBlockTerminator(bb_entry), 0);
		ASSERT_NE(LLVMIsACallInst(ir_choose), nullptr);
		ASSERT_EQ(LLVMGetNumArgOperands(ir_choose), 2u);
		EXPECT_EQ(LLVMGetOperand(ir_choose, 0), ir_second);
		EXPECT_EQ(LLVMGetOperand(ir_choose, 1), ir_first);
	}

	TEST (BackendLowering, ReusesDeclarationsAcrossMutualRecursion) {
		const backend::LoweredModule lm_module(
		    checkProgram("fn<int> main() = first(42);\nfn<int> first(int n) = second(n);\nfn<int> second(int n) = first(n);"));
		ASSERT_NO_THROW(lm_module.verify());
		const LLVMValueRef fn_main  = LLVMGetNamedFunction(lm_module.get(), "main");
		const LLVMValueRef fn_first = LLVMGetNextFunction(fn_main);
		ASSERT_NE(fn_first, nullptr);
		const LLVMValueRef fn_second = LLVMGetNextFunction(fn_first);
		ASSERT_NE(fn_second, nullptr);
		EXPECT_EQ(LLVMGetNextFunction(fn_second), nullptr);
		const LLVMValueRef ir_return = LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_second));
		const LLVMValueRef ir_call   = LLVMGetOperand(ir_return, 0);
		ASSERT_NE(LLVMIsACallInst(ir_call), nullptr);
		EXPECT_EQ(LLVMGetCalledValue(ir_call), fn_first);
	}

	TEST (BackendLowering, EmitsTextOutputForms) {
		for (const std::string s_call : { "println()", "println(true)", "println(1 -> int<64>)", "println(1 -> unsigned int)", "println(\"1\")" }) {
			const backend::LoweredModule module(checkConsoleProgram("fn<int> main() { " + s_call + "; return 42; }"));
			EXPECT_EQ(LLVMVerifyModule(module.get(), LLVMReturnStatusAction, nullptr), 0);
			EXPECT_NE(LLVMGetNamedFunction(module.get(), CLOTH_RT_SYMBOL(text_write)), nullptr);
		}
	}

	TEST (BackendLowering, EmitsOnlyReachableDispatchImplementations) {
		const char *source = R"(typedef<interface> Contract { pub mt<int> read(); }
typedef<class> Ready : Contract {
    pub Ready(int n) : () {}
    pub mt<int> read() = 42;
}
typedef<class> Unused : Contract {
    pub Unused(int n) : () {}
    pub mt<int> read() { print(1); return 0; }
}
fn<int> invoke(Contract value) = value.read();
fn<int> main() = invoke(Ready::new(0));)";
		for (const unsigned bits : nativeTargetWidths) {
			const auto                   program = checkConsoleProgram(source, { .sizeBits = bits });
			const backend::LoweredModule module(program);
			EXPECT_NE(LLVMGetNamedFunction(module.get(), "cloth.read"), nullptr);
			EXPECT_EQ(LLVMGetNamedFunction(module.get(), "cloth.read.1"), nullptr);
		}
	}

	TEST (BackendLowering, ChecksTheCapturedReceiverAroundArguments) {
		const char *source = R"(typedef<class> Item {
    pub Item(int value) : () {}
    pub mt<int> read(int n) = n;
}
fn<int> invalidate(Item item) { item::delete; return 7; }
fn<int> use(Item item) = item.read(invalidate(item));
fn<int> main() = use(Item::new(42));)";
		for (const unsigned bits : nativeTargetWidths) {
			SCOPED_TRACE(bits);
			const cloth::CheckedProgram  program = checkProgram(source, { .sizeBits = bits });
			const backend::LoweredModule module(program);
			ASSERT_NO_THROW(module.verify());
			const LLVMValueRef use        = LLVMGetNamedFunction(module.get(), "cloth.use");
			const LLVMValueRef check      = LLVMGetNamedFunction(module.get(), "cloth_rt_object_data");
			const LLVMValueRef invalidate = LLVMGetNamedFunction(module.get(), "cloth.invalidate");
			const LLVMValueRef read       = LLVMGetNamedFunction(module.get(), "cloth.read");
			ASSERT_NE(use, nullptr);
			ASSERT_NE(check, nullptr);
			ASSERT_NE(invalidate, nullptr);
			ASSERT_NE(read, nullptr);
			std::vector<LLVMValueRef> calls, receivers;
			for (LLVMBasicBlockRef block = LLVMGetFirstBasicBlock(use); block; block = LLVMGetNextBasicBlock(block)) {
				for (LLVMValueRef instruction = LLVMGetFirstInstruction(block); instruction; instruction = LLVMGetNextInstruction(instruction)) {
					if (!LLVMIsACallInst(instruction)) continue;
					calls.push_back(LLVMGetCalledValue(instruction));
					receivers.push_back(LLVMGetOperand(instruction, 0));
				}
			}
			ASSERT_EQ(calls, (std::vector<LLVMValueRef>{ check, invalidate, check, read }));
			EXPECT_EQ(receivers[0], receivers[2]);
			EXPECT_EQ(receivers[0], receivers[3]);
		}
	}

	TEST (BackendLowering, ReusesClosedInstancesAcrossCallersAndRecursion) {
		const char *source = R"(fn<T> identity<T>(T n) = n;
fn<T> step<T>(T n, int depth) = if (depth == 0) identity(n) else step(n, depth - 1);
fn<int<12>> narrow() = identity<int<12>>(42);
fn<int<12>> again() = identity<int<12>>(7);
fn<int> wide() = identity(11);
fn<T> unused<T>(T n) = n;
fn<int> main() = (step(narrow(), 2) -> int) + (again() -> int) - wide();)";
		for (const unsigned bits : nativeTargetWidths) {
			SCOPED_TRACE(bits);
			const cloth::CheckedProgram  program = checkProgram(source, { .sizeBits = bits });
			const backend::LoweredModule module(program);
			ASSERT_NO_THROW(module.verify());
			const auto calls = [] (LLVMValueRef function) {
				std::vector<LLVMValueRef> result;
				for (LLVMBasicBlockRef block = LLVMGetFirstBasicBlock(function); block; block = LLVMGetNextBasicBlock(block))
					for (LLVMValueRef inst = LLVMGetFirstInstruction(block); inst; inst = LLVMGetNextInstruction(inst))
						if (LLVMIsACallInst(inst)) result.push_back(LLVMGetCalledValue(inst));
				return result;
			};
			const auto narrow = calls(LLVMGetNamedFunction(module.get(), "cloth.narrow")), again = calls(LLVMGetNamedFunction(module.get(), "cloth.again")),
			           wide = calls(LLVMGetNamedFunction(module.get(), "cloth.wide"));
			ASSERT_EQ(narrow.size(), 1u);
			ASSERT_EQ(wide.size(), 1u);
			EXPECT_EQ(again, narrow);
			EXPECT_NE(narrow.front(), wide.front());
			EXPECT_EQ(LLVMGetIntTypeWidth(LLVMGetReturnType(LLVMGlobalGetValueType(narrow.front()))), 12u);
			EXPECT_EQ(LLVMGetIntTypeWidth(LLVMGetReturnType(LLVMGlobalGetValueType(wide.front()))), 32u);
			unsigned identities = 0;
			for (LLVMValueRef fn = LLVMGetFirstFunction(module.get()); fn; fn = LLVMGetNextFunction(fn)) {
				std::size_t length = 0;
				const char *name   = LLVMGetValueName2(fn, &length);
				if (std::string_view(name, length).starts_with("cloth.identity")) ++identities;
			}
			EXPECT_EQ(identities, 2u);
			const LLVMValueRef step = LLVMGetNamedFunction(module.get(), "cloth.step");
			ASSERT_NE(step, nullptr);
			const auto nested = calls(step);
			EXPECT_EQ(std::ranges::count(nested, step), 1);
			EXPECT_EQ(std::ranges::count(nested, narrow.front()), 1);
			EXPECT_EQ(LLVMGetNamedFunction(module.get(), "cloth.unused"), nullptr);
		}
	}

	TEST (BackendLowering, AdaptsCheckedEntriesToTheNativeCSignature) {
		for (const unsigned u_bits : nativeTargetWidths) {
			for (const char *source :
			     { "fn<int> main(string[] args) = 42;", "fn<int<12>> main(string[]? args) = 42;", "fn<isize> main() = 42;", "fn<void> main() {}" }) {
				SCOPED_TRACE(source);
				const cloth::CheckedProgram  program = checkProgram(source, { .sizeBits = u_bits });
				const backend::LoweredModule module(program);
				ASSERT_NO_THROW(module.verify());
				const LLVMValueRef native = LLVMGetNamedFunction(module.get(), "main");
				const LLVMValueRef cloth  = LLVMGetNamedFunction(module.get(), "cloth.main");
				ASSERT_NE(native, nullptr);
				ASSERT_NE(cloth, nullptr);
				EXPECT_EQ(LLVMGetLinkage(native), LLVMExternalLinkage);
				EXPECT_EQ(LLVMGetLinkage(cloth), LLVMInternalLinkage);
				EXPECT_EQ(LLVMGetIntTypeWidth(LLVMGetReturnType(LLVMGlobalGetValueType(native))), 32u);
				EXPECT_EQ(LLVMCountParams(native), LLVMCountParams(cloth) ? 2u : 0u);
			}
		}
	}

	TEST (BackendLowering, ReusesTheDeclaredDefaultAndPacksOrderedResults) {
		for (const unsigned u_bits : nativeTargetWidths) {
			const cloth::CheckedProgram  program = checkProgram(R"(
fn<int<12>, bool> pair(int<12> n ?: 42) = n, true;
fn<int> main() { def a, ok := pair(); def b, _ := pair(); return if (ok) (a + b -> int) else 0; }
)",
			                                                    { .sizeBits = u_bits });
			const backend::LoweredModule module(program);
			ASSERT_NO_THROW(module.verify());
			const LLVMValueRef fn_pair    = LLVMGetNamedFunction(module.get(), "cloth.pair");
			const LLVMValueRef fn_default = LLVMGetNamedFunction(module.get(), "cloth.pair.default.0");
			ASSERT_NE(fn_pair, nullptr);
			ASSERT_NE(fn_default, nullptr);
			ASSERT_NE(LLVMGetFirstUse(fn_default), nullptr);
			EXPECT_NE(LLVMGetNextUse(LLVMGetFirstUse(fn_default)), nullptr);
			const LLVMTypeRef results = LLVMGetReturnType(LLVMGlobalGetValueType(fn_pair));
			ASSERT_EQ(LLVMGetTypeKind(results), LLVMStructTypeKind);
			ASSERT_EQ(LLVMCountStructElementTypes(results), 2u);
			EXPECT_EQ(LLVMGetIntTypeWidth(LLVMStructGetTypeAtIndex(results, 0)), 12u);
		}
	}

}
