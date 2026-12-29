// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#ifndef CLOTH_BACKEND_LLVM_SCALAR_COMMON_H
#define CLOTH_BACKEND_LLVM_SCALAR_COMMON_H

#include "../checks.h"

#include <string.h>

static inline LLVMModuleRef ownerModule (LLVMBuilderRef b) {
	LLVMValueRef function = currentFunction(b);
	return function ? LLVMGetGlobalParent(function) : NULL;
}

static inline unsigned targetBits (LLVMBuilderRef b) {
	return 8 * LLVMPointerSize(LLVMGetModuleDataLayout(ownerModule(b)));
}

static inline LLVMValueRef integerConstant (LLVMTypeRef type, uint64_t value) {
	return LLVMConstInt(type, value, 0);
}

static inline LLVMValueRef callIntrinsic (LLVMBuilderRef b, const char *name, LLVMTypeRef *types, unsigned typeCount, LLVMValueRef *args, unsigned count) {
	unsigned     id = LLVMLookupIntrinsicID(name, strlen(name));
	LLVMValueRef fn = LLVMGetIntrinsicDeclaration(ownerModule(b), id, types, typeCount);
	return LLVMBuildCall2(b, LLVMGlobalGetValueType(fn), fn, args, count, "");
}

static inline LLVMValueRef intrinsic2 (LLVMBuilderRef b, const char *name, LLVMValueRef x, LLVMValueRef y) {
	LLVMTypeRef  t      = LLVMTypeOf(x);
	LLVMValueRef args[] = { x, y };
	return callIntrinsic(b, name, &t, 1, args, 2);
}

#endif
