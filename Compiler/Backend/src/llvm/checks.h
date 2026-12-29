// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#ifndef CLOTH_BACKEND_LLVM_CHECKS_H
#define CLOTH_BACKEND_LLVM_CHECKS_H

#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// LLVM reports layout sizes as 64-bit values even for a 32-bit target.
// Validate nested arrays and fields before narrowing a size to usize or
// using it as a pointer offset. This also catches wrapped LLVM layouts.
static inline bool addressableType (LLVMTargetDataRef data, LLVMTypeRef type) {
	if (!LLVMTypeIsSized(type)) return false;
	unsigned pointerBytes = LLVMPointerSize(data);
	uint64_t limit        = pointerBytes == 4 ? INT32_MAX : pointerBytes == 8 ? INT64_MAX : 0;
	if (!limit) return false;
	uint64_t size = LLVMABISizeOfType(data, type), alignment = LLVMABIAlignmentOfType(data, type);
	if (!alignment || alignment > limit || size > limit) return false;
	if (LLVMGetTypeKind(type) == LLVMArrayTypeKind) {
		LLVMTypeRef element = LLVMGetElementType(type);
		uint64_t    count   = LLVMGetArrayLength2(type);
		if (!addressableType(data, element)) return false;
		uint64_t stride = LLVMABISizeOfType(data, element);
		if (count && stride > limit / count) return false;
		if (size < count * stride) return false;
	} else if (LLVMGetTypeKind(type) == LLVMStructTypeKind) {
		uint64_t end = 0;
		for (unsigned i = 0, count = LLVMCountStructElementTypes(type); i < count; ++i) {
			LLVMTypeRef field = LLVMStructGetTypeAtIndex(type, i);
			if (!addressableType(data, field)) return false;
			uint64_t offset = LLVMOffsetOfElement(data, type, i), bytes = LLVMABISizeOfType(data, field);
			if (offset < end || offset > limit || bytes > limit - offset) return false;
			end = offset + bytes;
		}
		if (end > size) return false;
	}
	return true;
}

static inline LLVMValueRef currentFunction (LLVMBuilderRef builder) {
	LLVMBasicBlockRef block = LLVMGetInsertBlock(builder);
	if (!block || LLVMGetBasicBlockTerminator(block)) return NULL;
	return LLVMGetBasicBlockParent(block);
}

static inline unsigned floatWidth (LLVMTypeRef type) {
	switch (LLVMGetTypeKind(type)) {
		case LLVMHalfTypeKind:
			return 16;
		case LLVMFloatTypeKind:
			return 32;
		case LLVMDoubleTypeKind:
			return 64;
		default:
			return 0;
	}
}

static inline bool isFloating (LLVMTypeRef type) {
	return floatWidth(type) != 0;
}

static inline LLVMTypeRef componentType (LLVMTypeRef t, size_t index) {
	// Unlike LLVMArrayType2, insertvalue and extractvalue take an unsigned index.
	if (index > UINT32_MAX) return NULL;
	if (LLVMGetTypeKind(t) == LLVMArrayTypeKind && index < LLVMGetArrayLength2(t)) return LLVMGetElementType(t);
	if (LLVMGetTypeKind(t) == LLVMStructTypeKind && index < LLVMCountStructElementTypes(t)) return LLVMStructGetTypeAtIndex(t, (unsigned)index);
	return NULL;
}

#endif
