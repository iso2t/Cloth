// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <llvm-c/Core.h>

namespace cloth {
	struct ResolvedType;
}

namespace backend::detail {
	class ScalarLowering;

	struct RangeValue {
		LLVMValueRef start;
		LLVMValueRef end;
		LLVMValueRef inclusive; // Predicate in SSA, one byte in the aggregate.

		static LLVMTypeRef  constraintType (LLVMTypeRef endpoint);
		static RangeValue   unpack (LLVMBuilderRef builder, LLVMValueRef value);
		static RangeValue   unpackChecked (LLVMBuilderRef builder, LLVMValueRef value, const ScalarLowering &scalars, const cloth::ResolvedType &endpoint);
		static LLVMValueRef equalPacked (LLVMBuilderRef builder, LLVMValueRef left, LLVMValueRef right, const ScalarLowering &scalars,
		                                 const cloth::ResolvedType &endpoint, bool isNullable);
		LLVMValueRef        pack (LLVMBuilderRef builder, LLVMTypeRef type) const;
		LLVMValueRef        equal (LLVMBuilderRef builder, const RangeValue &other, const ScalarLowering &scalars, const cloth::ResolvedType &endpoint) const;
	};
}
