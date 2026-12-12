// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>

namespace backend::detail {

	class ScalarLowering;

	class BuiltinLowering {
	public:
		BuiltinLowering (LLVMModuleRef module, LLVMBuilderRef builder, ScalarLowering &scalars);
		LLVMValueRef floatText (const cloth::ResolvedType &type, LLVMValueRef value);
		LLVMValueRef formatScalar (const cloth::ResolvedType &type, std::span<const LLVMValueRef> operands);
		LLVMValueRef textIntrinsic (cloth::LibraryIntrinsic operation, LLVMTypeRef result, std::span<const LLVMValueRef> operands);
		LLVMValueRef floatAbs (LLVMValueRef value);
		LLVMValueRef callMath (const char *name, std::initializer_list<LLVMValueRef> arguments);
		LLVMValueRef integerZeros (LLVMValueRef value, bool leading);
		LLVMValueRef integerText (const cloth::ResolvedType &type, LLVMValueRef value, LLVMValueRef radix);
		LLVMValueRef equalText (LLVMValueRef left, LLVMValueRef right, bool optional);
		LLVMValueRef enumName (const cloth::ResolvedType &type, LLVMValueRef tag);
		LLVMValueRef join (std::span<const LLVMValueRef> parts);
		LLVMValueRef address (LLVMValueRef value);
		LLVMValueRef call (const char *name, LLVMTypeRef result, std::initializer_list<LLVMValueRef> arguments);
		LLVMValueRef number (unsigned bits, std::uint64_t value) const;
		void         guard (LLVMValueRef failure, const char *message, LLVMValueRef reporter = nullptr);

	private:
		LLVMValueRef output (const char *name, LLVMTypeRef result, std::initializer_list<LLVMValueRef> arguments);

		LLVMModuleRef   mod_module;
		LLVMBuilderRef  ir_builder;
		ScalarLowering &sl_scalars;
	};
}
