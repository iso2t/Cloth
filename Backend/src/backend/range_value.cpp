// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/scalar_lowering.hpp>

#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <token/token.hpp>

namespace backend::detail {
	namespace {
		enum Field : unsigned { Start, End, Inclusive, FieldCount };
	}

	LLVMTypeRef RangeValue::constraintType (LLVMTypeRef endpoint) {
		const LLVMContextRef ctx_context = LLVMGetTypeContext(endpoint);
		LLVMTypeRef          v_fields[]  = { endpoint, endpoint, LLVMInt8TypeInContext(ctx_context) };
		return LLVMStructTypeInContext(ctx_context, v_fields, FieldCount, false);
	}

	RangeValue RangeValue::unpack (LLVMBuilderRef builder, LLVMValueRef value) {
		return { .start     = LLVMBuildExtractValue(builder, value, Start, ""),
		         .end       = LLVMBuildExtractValue(builder, value, End, ""),
		         .inclusive = LLVMBuildIsNotNull(builder, LLVMBuildExtractValue(builder, value, Inclusive, ""), "") };
	}

	RangeValue RangeValue::unpackChecked (LLVMBuilderRef builder, LLVMValueRef value, const ScalarLowering &scalars, const cloth::ResolvedType &endpoint) {
		const RangeValue range = unpack(builder, value);
		if (endpoint.floating()) scalars.checkFiniteRangeBounds(range.start, range.end, endpoint.width);
		return range;
	}

	LLVMValueRef RangeValue::pack (LLVMBuilderRef builder, LLVMTypeRef type) const {
		LLVMValueRef       ir_value = LLVMBuildInsertValue(builder, LLVMGetUndef(type), start, Start, "");
		ir_value                   = LLVMBuildInsertValue(builder, ir_value, end, End, "");
		const LLVMValueRef ir_flag = LLVMBuildZExt(builder, inclusive, LLVMStructGetTypeAtIndex(type, Inclusive), "");
		return LLVMBuildInsertValue(builder, ir_value, ir_flag, Inclusive, "");
	}

	LLVMValueRef RangeValue::equal (LLVMBuilderRef builder, const RangeValue &other, const ScalarLowering &scalars, const cloth::ResolvedType &endpoint) const {
		const LLVMValueRef ir_sameStart     = scalars.compare(cloth::OEqual, start, other.start, endpoint);
		const LLVMValueRef ir_sameEnd       = scalars.compare(cloth::OEqual, end, other.end, endpoint);
		const LLVMValueRef ir_sameInclusion = LLVMBuildICmp(builder, LLVMIntEQ, inclusive, other.inclusive, "");
		return LLVMBuildAnd(builder, LLVMBuildAnd(builder, ir_sameStart, ir_sameEnd, ""), ir_sameInclusion, "");
	}

	LLVMValueRef RangeValue::equalPacked (LLVMBuilderRef builder, LLVMValueRef left, LLVMValueRef right, const ScalarLowering &scalars,
	                                      const cloth::ResolvedType &endpoint, bool isNullable) {
		LLVMValueRef bothPresent = nullptr;
		if (isNullable && endpoint.floating()) {
			const LLVMValueRef rightPresent = scalars.predicate(nullable::presence(builder, right));
			const LLVMValueRef leftPresent  = scalars.predicate(nullable::presence(builder, left));
			bothPresent                     = LLVMBuildAnd(builder, leftPresent, rightPresent, "");
		}
		const auto read = [&] (LLVMValueRef value) {
			if (isNullable) value = nullable::payload(builder, value);
			// Presence alone decides equality if either range is absent. Its payload can be poison.
			if (bothPresent) value = LLVMBuildSelect(builder, bothPresent, value, LLVMConstNull(LLVMTypeOf(value)), "");
			return unpackChecked(builder, value, scalars, endpoint);
		};
		const RangeValue   range_left  = read(left);
		const RangeValue   range_right = read(right);
		const LLVMValueRef ir_equal    = range_left.equal(builder, range_right, scalars, endpoint);
		return isNullable ? nullable::equal(builder, left, right, ir_equal) : ir_equal;
	}
}
