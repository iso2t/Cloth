// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>

#include <llvm-c/Core.h>
#include <semantic/checked_program.hpp>

namespace backend::detail {

	// Returns null for types whose representation belongs to another lowering path.
	LLVMTypeRef  scalarType (LLVMContextRef context, cloth::TargetLayout layout, const cloth::ResolvedType &type);
	LLVMValueRef scalarConstant (LLVMTypeRef type, const cloth::NumericConstant &value);
	LLVMValueRef namedConstant (LLVMModuleRef module, LLVMTypeRef type, const cloth::ConstantValue &value);

	struct RangeStep {
		LLVMValueRef value;
		LLVMValueRef representable;
	};

	class ScalarLowering {
	public:
		ScalarLowering (LLVMModuleRef module, LLVMBuilderRef builder, cloth::TargetLayout layout);
		[[nodiscard]] LLVMTypeRef type (const cloth::ResolvedType &resolved) const;
		LLVMValueRef              convert (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination) const;
		LLVMValueRef              checkedCast (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination,
		                                       const cloth::ExpressionInfo &cast) const;
		LLVMValueRef              predicate (LLVMValueRef integer) const;
		LLVMValueRef              boolean (LLVMValueRef predicate) const;
		LLVMValueRef              roundFloat (LLVMValueRef value) const;
		LLVMValueRef              checkedArrayIndex (LLVMValueRef index, bool isUnsigned, std::uint64_t length) const;
		LLVMValueRef              checkedArrayIndex (LLVMValueRef index, bool isUnsigned, LLVMValueRef length) const;
		void                      checkArrayLength (LLVMValueRef length, std::uint64_t expected) const;
		// Returns an LLVM i1. Nullable scalars support equality and inequality.
		LLVMValueRef compare (cloth::Operator op, LLVMValueRef left, LLVMValueRef right, const cloth::ResolvedType &operandType) const;
		LLVMValueRef binary (cloth::Operator op, LLVMValueRef left, LLVMValueRef right, const cloth::ResolvedType &operandType) const;
		LLVMValueRef shift (cloth::Operator op, LLVMValueRef left, LLVMValueRef count, const cloth::ResolvedType &leftType, bool unsignedCount) const;

		void             checkFiniteRangeBounds (LLVMValueRef start, LLVMValueRef end, unsigned width) const;
		LLVMValueRef     withinRangeEnd (LLVMValueRef value, LLVMValueRef end, LLVMValueRef inclusive, const cloth::ResolvedType &type) const;
		RangeStep        rangeStep (cloth::Operator op, LLVMValueRef current, LLVMValueRef amount, const cloth::ResolvedType &type) const;
		void             guardRangeProgress (LLVMValueRef unchanged, LLVMValueRef canContinue) const;
		void             requireValidIndex (LLVMValueRef valid) const;

	private:
		using FailureDeclaration = LLVMValueRef (*)(LLVMModuleRef module);
		void             failIf (LLVMValueRef condition, FailureDeclaration declareFailure) const;
		LLVMValueRef     checkedBelow (LLVMValueRef value, bool isUnsigned, LLVMValueRef limit, FailureDeclaration failure) const;
		void             guardDivisor (LLVMValueRef dividend, LLVMValueRef divisor, bool isUnsigned) const;
		LLVMValueRef     nonFinite (LLVMValueRef value, unsigned width) const;
		RangeStep        wideRangeProduct (LLVMValueRef left, LLVMValueRef right, bool isUnsigned) const;
		LLVMValueRef     rangeDivision (cloth::Operator op, LLVMValueRef dividend, LLVMValueRef divisor, const cloth::ResolvedType &type) const;
		LLVMValueRef     integerPower (LLVMValueRef base, LLVMValueRef exponent, bool isUnsigned) const;
		LLVMValueRef     floatToInteger (LLVMValueRef value, LLVMTypeRef target, bool isUnsigned) const;
		LLVMValueRef     basicFloat (LLVMOpcode opcode, const char *operation, LLVMValueRef left, LLVMValueRef right) const;
		LLVMValueRef     convertHalf (LLVMValueRef value) const;
		LLVMValueRef     extendHalf (LLVMValueRef value) const;
		LLVMValueRef     roundHalf (LLVMValueRef value) const;

		LLVMModuleRef       mod_module;
		LLVMBuilderRef      ir_builder;
		cloth::TargetLayout tl_layout;
	};
}
