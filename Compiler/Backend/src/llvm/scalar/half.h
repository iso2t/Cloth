// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#ifndef CLOTH_BACKEND_LLVM_SCALAR_HALF_H
#define CLOTH_BACKEND_LLVM_SCALAR_HALF_H

#include "common.h"

// Decode binary16 without relying on the calling convention of a
// target-specific half conversion library.
static inline LLVMValueRef extendHalf (LLVMBuilderRef b, LLVMValueRef value) {
	LLVMContextRef ctx = LLVMGetTypeContext(LLVMTypeOf(value));
	LLVMTypeRef    i32 = LLVMInt32TypeInContext(ctx), single = LLVMFloatTypeInContext(ctx);
	LLVMValueRef   raw       = LLVMBuildBitCast(b, value, LLVMInt16TypeInContext(ctx), "");
	LLVMValueRef   bits      = LLVMBuildZExt(b, raw, i32, "");
	LLVMValueRef   sign      = LLVMBuildShl(b, LLVMBuildAnd(b, bits, integerConstant(i32, 0x8000), ""), integerConstant(i32, 16), "");
	LLVMValueRef   magnitude = LLVMBuildAnd(b, bits, integerConstant(i32, 0x7fff), "");
	LLVMValueRef   fraction  = LLVMBuildAnd(b, magnitude, integerConstant(i32, 0x3ff), "");
	LLVMValueRef   normal    = LLVMBuildAdd(b, LLVMBuildShl(b, magnitude, integerConstant(i32, 13), ""), integerConstant(i32, (127 - 15) << 23), "");
	LLVMValueRef   special   = LLVMBuildOr(b, LLVMBuildShl(b, fraction, integerConstant(i32, 13), ""), integerConstant(i32, 0x7f800000), "");
	LLVMValueRef   small     = LLVMBuildFMul(b, LLVMBuildUIToFP(b, fraction, single, ""), LLVMConstReal(single, 0x1p-24), "");
	LLVMValueRef   high      = LLVMBuildICmp(b, LLVMIntUGE, magnitude, integerConstant(i32, 0x7c00), "");
	LLVMValueRef   result    = LLVMBuildSelect(b, high, special, normal, "");
	LLVMValueRef   subnormal = LLVMBuildBitCast(b, small, i32, "");
	LLVMValueRef   low       = LLVMBuildICmp(b, LLVMIntULT, magnitude, integerConstant(i32, 0x400), "");
	result                   = LLVMBuildSelect(b, low, subnormal, result, "");
	return LLVMBuildBitCast(b, LLVMBuildOr(b, sign, result, ""), single, "");
}

static inline LLVMValueRef roundHalf (LLVMBuilderRef b, LLVMValueRef value) {
	LLVMContextRef ctx = LLVMGetTypeContext(LLVMTypeOf(value));
	LLVMTypeRef    i64 = LLVMInt64TypeInContext(ctx);
	LLVMValueRef   one = integerConstant(i64, 1), zero = LLVMConstNull(i64);
	LLVMValueRef   bits        = LLVMBuildBitCast(b, value, i64, "");
	LLVMValueRef   sign        = LLVMBuildAnd(b, LLVMBuildLShr(b, bits, integerConstant(i64, 48), ""), integerConstant(i64, 0x8000), "");
	LLVMValueRef   exp         = LLVMBuildAnd(b, LLVMBuildLShr(b, bits, integerConstant(i64, 52), ""), integerConstant(i64, 0x7ff), "");
	LLVMValueRef   fraction    = LLVMBuildAnd(b, bits, integerConstant(i64, (UINT64_C(1) << 52) - 1), "");
	LLVMValueRef   significand = LLVMBuildOr(b, fraction, integerConstant(i64, UINT64_C(1) << 52), "");

	// Round to nearest, ties to even. Normal values discard 42 bits
	// and subnormal values discard up to 53 bits.
	const unsigned minimum = 1023 - 14, midpoint = 1023 - 25;

	LLVMValueRef normal  = LLVMBuildICmp(b, LLVMIntUGE, exp, integerConstant(i64, minimum), "");
	LLVMValueRef tiny    = LLVMBuildICmp(b, LLVMIntULT, exp, integerConstant(i64, midpoint), "");
	LLVMValueRef clamped = LLVMBuildSelect(b, tiny, integerConstant(i64, midpoint), exp, "");
	clamped              = LLVMBuildSelect(b, normal, integerConstant(i64, minimum), clamped, "");
	LLVMValueRef shift   = LLVMBuildSub(b, integerConstant(i64, 42 + minimum), clamped, "");

	LLVMValueRef lastBit = LLVMBuildAnd(b, LLVMBuildLShr(b, significand, shift, ""), one, "");
	LLVMValueRef halfway = LLVMBuildShl(b, one, LLVMBuildSub(b, shift, one, ""), "");
	LLVMValueRef bias    = LLVMBuildAdd(b, LLVMBuildSub(b, halfway, one, ""), lastBit, "");
	LLVMValueRef rounded = LLVMBuildLShr(b, LLVMBuildAdd(b, significand, bias, ""), shift, "");

	LLVMValueRef exponent  = LLVMBuildShl(b, LLVMBuildSub(b, exp, integerConstant(i64, minimum), ""), integerConstant(i64, 10), "");
	LLVMValueRef magnitude = LLVMBuildAdd(b, rounded, LLVMBuildSelect(b, normal, exponent, zero, ""), "");
	magnitude              = LLVMBuildSelect(b, tiny, zero, magnitude, "");
	LLVMValueRef overflow  = LLVMBuildICmp(b, LLVMIntUGT, exp, integerConstant(i64, 1023 + 15), "");
	magnitude              = LLVMBuildSelect(b, overflow, integerConstant(i64, 0x7c00), magnitude, "");
	LLVMValueRef payload   = LLVMBuildIsNotNull(b, fraction, "");
	LLVMValueRef nan       = LLVMBuildAnd(b, LLVMBuildICmp(b, LLVMIntEQ, exp, integerConstant(i64, 0x7ff), ""), payload, "");
	magnitude              = LLVMBuildSelect(b, nan, integerConstant(i64, 0x7e00), magnitude, "");
	LLVMValueRef raw       = LLVMBuildTrunc(b, LLVMBuildOr(b, sign, magnitude, ""), LLVMInt16TypeInContext(ctx), "");
	return LLVMBuildBitCast(b, raw, LLVMHalfTypeInContext(ctx), "");
}

static inline LLVMValueRef convertHalf (LLVMBuilderRef b, LLVMValueRef value) {
	LLVMModuleRef  module = ownerModule(b);
	LLVMContextRef ctx    = LLVMGetModuleContext(module);
	bool           extend = LLVMGetTypeKind(LLVMTypeOf(value)) == LLVMHalfTypeKind;
	LLVMTypeRef    dest   = extend ? LLVMFloatTypeInContext(ctx) : LLVMHalfTypeInContext(ctx);
	if (!extend) value = LLVMBuildFPCast(b, value, LLVMDoubleTypeInContext(ctx), "");
	if (LLVMIsAConstantFP(value)) return LLVMBuildFPCast(b, value, dest, "");

	const char  *name = extend ? "cloth.fp16.extend" : "cloth.fp16.round";
	LLVMValueRef fn   = LLVMGetNamedFunction(module, name);
	if (!fn) {
		LLVMTypeRef input = LLVMTypeOf(value);
		fn                = LLVMAddFunction(module, name, LLVMFunctionType(dest, &input, 1, 0));
		LLVMSetLinkage(fn, LLVMInternalLinkage);
		LLVMBasicBlockRef site = LLVMGetInsertBlock(b);
		LLVMPositionBuilderAtEnd(b, LLVMAppendBasicBlockInContext(ctx, fn, "entry"));
		LLVMValueRef param = LLVMGetParam(fn, 0);
		LLVMBuildRet(b, extend ? extendHalf(b, param) : roundHalf(b, param));
		LLVMPositionBuilderAtEnd(b, site);
	}
	return LLVMBuildCall2(b, LLVMGlobalGetValueType(fn), fn, &value, 1, "");
}

#endif
