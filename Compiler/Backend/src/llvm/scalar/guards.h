// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#ifndef CLOTH_BACKEND_LLVM_SCALAR_GUARDS_H
#define CLOTH_BACKEND_LLVM_SCALAR_GUARDS_H

#include "common.h"

// Branch before an operation that would otherwise produce LLVM poison.
// Reuse a single noreturn declaration for each Cloth runtime failure.
static inline void failIf (LLVMBuilderRef b, LLVMValueRef condition, const char *name) {
	if (LLVMIsNull(condition)) return;
	LLVMModuleRef     module  = ownerModule(b);
	LLVMContextRef    ctx     = LLVMGetModuleContext(module);
	LLVMValueRef      fn      = LLVMGetBasicBlockParent(LLVMGetInsertBlock(b));
	LLVMBasicBlockRef failure = LLVMAppendBasicBlockInContext(ctx, fn, "failure");
	LLVMBasicBlockRef valid   = LLVMAppendBasicBlockInContext(ctx, fn, "valid");
	LLVMBuildCondBr(b, condition, failure, valid);
	LLVMPositionBuilderAtEnd(b, failure);
	LLVMValueRef handler = LLVMGetNamedFunction(module, name);
	if (!handler) {
		LLVMTypeRef type = LLVMFunctionType(LLVMVoidTypeInContext(ctx), NULL, 0, 0);
		handler          = LLVMAddFunction(module, name, type);
		unsigned kind    = LLVMGetEnumAttributeKindForName("noreturn", 8);
		LLVMAddAttributeAtIndex(handler, LLVMAttributeFunctionIndex, LLVMCreateEnumAttribute(ctx, kind, 0));
	}
	LLVMBuildCall2(b, LLVMGlobalGetValueType(handler), handler, NULL, 0, "");
	LLVMBuildUnreachable(b);
	LLVMPositionBuilderAtEnd(b, valid);
}

static inline void guardDivisor (LLVMBuilderRef b, LLVMValueRef x, LLVMValueRef y, bool sign) {
	LLVMTypeRef t = LLVMTypeOf(y);
	failIf(b, LLVMBuildIsNull(b, y, ""), "cloth_rt_divide_by_zero");
	if (!sign) return;
	LLVMValueRef minusOne = LLVMBuildICmp(b, LLVMIntEQ, y, LLVMConstAllOnes(t), "");
	if (LLVMIsNull(minusOne)) return;
	LLVMValueRef shift = LLVMConstInt(t, LLVMGetIntTypeWidth(t) - 1, 0);
	LLVMValueRef min   = LLVMBuildShl(b, LLVMConstInt(t, 1, 0), shift, "");
	LLVMValueRef atMin = LLVMBuildICmp(b, LLVMIntEQ, x, min, "");
	failIf(b, LLVMBuildAnd(b, minusOne, atMin, ""), "cloth_rt_signed_division_overflow");
}

#endif
