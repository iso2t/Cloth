// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#ifndef CLOTH_BACKEND_LLVM_SCALAR_X87_H
#define CLOTH_BACKEND_LLVM_SCALAR_X87_H

#include "common.h"

#include <stdio.h>

static inline bool x87Target (LLVMModuleRef module) {
	const char *triple = LLVMGetTarget(module);
	return triple && triple[0] == 'i' && triple[1] >= '3' && triple[1] <= '6' && triple[2] == '8' && triple[3] == '6' && (!triple[4] || triple[4] == '-');
}

static inline bool usesX87 (LLVMBuilderRef b) {
	return targetBits(b) == 32 && x87Target(ownerModule(b));
}

// x87 can keep excess precision across operations. Round through a
// volatile load from an entry slot so loops reuse the same storage.
static inline LLVMValueRef roundFloat (LLVMBuilderRef b, LLVMValueRef value) {
	LLVMTypeRef type = LLVMTypeOf(value);
	if (LLVMIsConstant(value) || LLVMGetTypeKind(type) == LLVMHalfTypeKind || !usesX87(b)) return value;
	LLVMBasicBlockRef site  = LLVMGetInsertBlock(b);
	LLVMBasicBlockRef entry = LLVMGetEntryBasicBlock(LLVMGetBasicBlockParent(site));
	LLVMValueRef      first = LLVMGetFirstInstruction(entry);
	if (first)
		LLVMPositionBuilderBefore(b, first);
	else
		LLVMPositionBuilderAtEnd(b, entry);
	LLVMValueRef slot = LLVMBuildAlloca(b, type, "");
	LLVMPositionBuilderAtEnd(b, site);
	LLVMBuildStore(b, value, slot);
	LLVMValueRef rounded = LLVMBuildLoad2(b, type, slot, "");
	LLVMSetVolatile(rounded, true);
	return rounded;
}

// The least significant set bit of an exact binary64 midpoint is
// half an ulp, with additional discarded bits for subnormal values.
static inline LLVMValueRef binary64Midpoint (LLVMBuilderRef b, LLVMValueRef wide) {
	LLVMContextRef ctx = LLVMGetTypeContext(LLVMTypeOf(wide));
	LLVMTypeRef    i16 = LLVMInt16TypeInContext(ctx), i80 = LLVMIntTypeInContext(ctx, 80);
	LLVMValueRef   bits      = LLVMBuildBitCast(b, wide, i80, "");
	LLVMValueRef   signExp   = LLVMBuildTrunc(b, LLVMBuildLShr(b, bits, integerConstant(i80, 64), ""), i16, "");
	LLVMValueRef   exp       = LLVMBuildAnd(b, signExp, integerConstant(i16, 0x7fff), "");
	LLVMValueRef   minNormal = integerConstant(i16, 16383 - 1022);
	LLVMValueRef   lost      = LLVMBuildSub(b, minNormal, exp, "");
	LLVMValueRef   small     = LLVMBuildICmp(b, LLVMIntULT, exp, minNormal, "");
	LLVMValueRef   extra     = LLVMBuildSelect(b, small, lost, LLVMConstNull(i16), "");
	LLVMValueRef   halfBit   = LLVMBuildAdd(b, integerConstant(i16, 64 - 53 - 1), extra, "");

	LLVMValueRef fraction = LLVMBuildTrunc(b, bits, LLVMInt64TypeInContext(ctx), "");
	LLVMValueRef zeros    = intrinsic2(b, "llvm.cttz", fraction, LLVMConstNull(LLVMInt1TypeInContext(ctx)));
	LLVMValueRef midpoint = LLVMBuildICmp(b, LLVMIntEQ, LLVMBuildTrunc(b, zeros, i16, ""), halfBit, "");
	return LLVMBuildAnd(b, midpoint, LLVMBuildICmp(b, LLVMIntULE, exp, integerConstant(i16, 16383 + 1023), ""), "");
}

static inline LLVMValueRef metadataText (LLVMContextRef ctx, const char *text) {
	return LLVMMetadataAsValue(ctx, LLVMMDStringInContext2(ctx, text, strlen(text)));
}

// Lowering appends at the end of the current block. Temporarily
// borrow the module builder for the helper body and resume there.
static inline void buildX87Arithmetic (LLVMBuilderRef b, LLVMValueRef fn, LLVMOpcode opcode, const char *operation) {
	LLVMContextRef    ctx   = LLVMGetTypeContext(LLVMTypeOf(fn));
	LLVMBasicBlockRef site  = LLVMGetInsertBlock(b);
	LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(ctx, fn, "entry");
	LLVMBasicBlockRef tie   = LLVMAppendBasicBlockInContext(ctx, fn, "midpoint");
	LLVMBasicBlockRef done  = LLVMAppendBasicBlockInContext(ctx, fn, "rounded");

	LLVMPositionBuilderAtEnd(b, entry);
	LLVMTypeRef  extended = LLVMX86FP80TypeInContext(ctx), target = LLVMDoubleTypeInContext(ctx);
	LLVMValueRef x       = LLVMBuildFPExt(b, LLVMGetParam(fn, 0), extended, "");
	LLVMValueRef y       = LLVMBuildFPExt(b, LLVMGetParam(fn, 1), extended, "");
	LLVMValueRef wide    = LLVMBuildBinOp(b, opcode, x, y, "");
	LLVMValueRef rounded = LLVMBuildFPTrunc(b, wide, target, "");
	LLVMBuildCondBr(b, binary64Midpoint(b, wide), tie, done);
	LLVMPositionBuilderAtEnd(b, done);
	LLVMBuildRet(b, rounded);

	// Re-evaluate a midpoint toward the other binary64 neighbor.
	// Restore the caller's rounding mode before the final conversion.
	LLVMPositionBuilderAtEnd(b, tie);
	LLVMValueRef up        = LLVMBuildFCmp(b, LLVMRealOLT, LLVMBuildFPExt(b, rounded, extended, ""), wide, "");
	LLVMTypeRef  mode      = LLVMInt32TypeInContext(ctx);
	LLVMValueRef direction = LLVMBuildSelect(b, up, integerConstant(mode, 2), integerConstant(mode, 3), "");
	LLVMValueRef saved     = callIntrinsic(b, "llvm.get.rounding", NULL, 0, NULL, 0);
	callIntrinsic(b, "llvm.set.rounding", NULL, 0, &direction, 1);
	LLVMValueRef dynamic = metadataText(ctx, "round.dynamic"), strict = metadataText(ctx, "fpexcept.strict");
	LLVMValueRef args[] = { x, y, dynamic, strict };
	char         constrained[64];
	snprintf(constrained, sizeof constrained, "llvm.experimental.constrained.%s", operation);
	LLVMValueRef directed = callIntrinsic(b, constrained, &extended, 1, args, 4);
	callIntrinsic(b, "llvm.set.rounding", NULL, 0, &saved, 1);
	LLVMTypeRef  types[]    = { target, extended };
	LLVMValueRef castArgs[] = { directed, dynamic, strict };
	LLVMBuildRet(b, callIntrinsic(b, "llvm.experimental.constrained.fptrunc", types, 2, castArgs, 3));
	LLVMPositionBuilderAtEnd(b, site);
}

static inline LLVMValueRef basicFloat (LLVMBuilderRef b, LLVMOpcode opcode, const char *op, LLVMValueRef x, LLVMValueRef y) {
	LLVMTypeRef t = LLVMTypeOf(x);
	if (LLVMGetTypeKind(t) != LLVMDoubleTypeKind || (LLVMIsConstant(x) && LLVMIsConstant(y)) || !usesX87(b)) return LLVMBuildBinOp(b, opcode, x, y, "");

	LLVMModuleRef module = ownerModule(b);
	char          name[32];
	snprintf(name, sizeof name, "cloth.fp64.%s", op);
	LLVMValueRef fn = LLVMGetNamedFunction(module, name);
	if (!fn) {
		LLVMTypeRef params[] = { t, t };
		fn                   = LLVMAddFunction(module, name, LLVMFunctionType(t, params, 2, 0));
		LLVMSetLinkage(fn, LLVMInternalLinkage);
		unsigned kind = LLVMGetEnumAttributeKindForName("strictfp", 8);
		LLVMAddAttributeAtIndex(fn, LLVMAttributeFunctionIndex, LLVMCreateEnumAttribute(LLVMGetModuleContext(module), kind, 0));
		buildX87Arithmetic(b, fn, opcode, op);
	}
	LLVMValueRef args[] = { x, y };
	return LLVMBuildCall2(b, LLVMGlobalGetValueType(fn), fn, args, 2, "");
}

#endif
