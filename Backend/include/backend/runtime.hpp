// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <vector>

#include <llvm-c/Types.h>

namespace backend::detail {
	LLVMValueRef callRuntime (LLVMBuilderRef builder, LLVMModuleRef module, const char *name, LLVMTypeRef result, std::vector<LLVMValueRef> arguments);
	[[nodiscard]] LLVMValueRef declareProcessArguments (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareReleaseArguments (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareNewIdentity (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareExit (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareExitMessage (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareDivideByZero (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareSignedDivisionOverflow (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareNegativeIntegerExponent (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareShiftCountOutOfRange (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareInvalidFloatToInteger (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareNonFiniteRangeEndpoint (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareNonFiniteRangeStep (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareAmbiguousEquality (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayIndexOutOfBounds (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayLengthMismatch (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayAssign (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayReserve (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayAppend (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayInsert (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayRemoveAt (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayClear (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareArrayRelease (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareHeapRelease (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareRuntimeError (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareStalledRange (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareMultiplyWords (LLVMModuleRef module);
	[[nodiscard]] LLVMValueRef declareDivideWords (LLVMModuleRef module);
}
