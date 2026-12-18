// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Operators.rst

#include <backend/nullable_value.hpp>
#include <backend/runtime.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/string_value.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/target_layout.hpp>
#include <token/token.hpp>

namespace backend::detail {
	namespace {
		LLVMValueRef integerConstant (LLVMTypeRef type, std::uint64_t value) {
			return LLVMConstInt(type, value, false);
		}

		LLVMValueRef wordOperandSlot (LLVMBuilderRef builder, LLVMValueRef operand, LLVMTypeRef bufferType, bool isUnsigned) {
			const LLVMValueRef ir_slot = allocateEntrySlot(builder, bufferType);
			LLVMBuildStore(builder, LLVMBuildIntCast2(builder, operand, bufferType, !isUnsigned, ""), ir_slot);
			return ir_slot;
		}

		LLVMIntPredicate integerPredicate (cloth::Operator op, bool isUnsigned) {
			switch (op) {
				case cloth::OEqual:
					return LLVMIntEQ;
				case cloth::ONotEqual:
					return LLVMIntNE;
				case cloth::OLess:
					return isUnsigned ? LLVMIntULT : LLVMIntSLT;
				case cloth::OLessEqual:
					return isUnsigned ? LLVMIntULE : LLVMIntSLE;
				case cloth::OGreater:
					return isUnsigned ? LLVMIntUGT : LLVMIntSGT;
				case cloth::OGreaterEqual:
					return isUnsigned ? LLVMIntUGE : LLVMIntSGE;
				default:
					throw std::logic_error("Invalid primitive integer comparison");
			}
		}

		LLVMRealPredicate floatPredicate (cloth::Operator op) {
			switch (op) {
				case cloth::OEqual:
					return LLVMRealOEQ;
				case cloth::ONotEqual:
					return LLVMRealUNE;
				case cloth::OLess:
					return LLVMRealOLT;
				case cloth::OLessEqual:
					return LLVMRealOLE;
				case cloth::OGreater:
					return LLVMRealOGT;
				case cloth::OGreaterEqual:
					return LLVMRealOGE;
				default:
					throw std::logic_error("Invalid primitive floating comparison");
			}
		}

		LLVMValueRef intrinsic (LLVMModuleRef module, std::string_view name, LLVMTypeRef *types, unsigned count) {
			return LLVMGetIntrinsicDeclaration(module, LLVMLookupIntrinsicID(name.data(), name.size()), types, count);
		}

		// On 32-bit targets LLVM can request unavailable i128 conversion helpers for widths 65 through 128.
		LLVMValueRef wideIntegerToFloat (LLVMModuleRef module, LLVMBuilderRef builder, LLVMValueRef value, bool isUnsigned, LLVMTypeRef target) {
			const auto context   = LLVMGetModuleContext(module);
			auto       wide      = LLVMTypeOf(value);
			const auto zero      = LLVMConstNull(wide);
			const auto negative  = isUnsigned ? nullptr : LLVMBuildICmp(builder, LLVMIntSLT, value, zero, "");
			const auto magnitude = negative ? LLVMBuildSelect(builder, negative, LLVMBuildNeg(builder, value, ""), value, "") : value;

			// Retain 63 significant bits so a signed i64 conversion has room for the magnitude.
			// The low bit records any discarded ones, distinguishing an exact midpoint from a value above it.
			const auto   ctlz    = intrinsic(module, "llvm.ctlz", &wide, 1);
			LLVMValueRef args[]  = { magnitude, LLVMConstNull(LLVMInt1TypeInContext(context)) };
			const auto   leading = LLVMBuildCall2(builder, LLVMGlobalGetValueType(ctlz), ctlz, args, 2, "");
			const auto   excess  = integerConstant(wide, LLVMGetIntTypeWidth(wide) - 63);
			const auto   distance  = LLVMBuildSub(builder, excess, leading, "");
			const auto   shift     = LLVMBuildSelect(builder, LLVMBuildICmp(builder, LLVMIntULT, leading, excess, ""), distance, zero, "");
			const auto high      = LLVMBuildLShr(builder, magnitude, shift, "");
			const auto discarded = LLVMBuildICmp(builder, LLVMIntNE, LLVMBuildShl(builder, high, shift, ""), magnitude, "");
			const auto i64       = LLVMInt64TypeInContext(context);
			const auto   sticky    = LLVMBuildZExt(builder, discarded, i64, "");
			const auto   rounded   = LLVMBuildOr(builder, LLVMBuildTrunc(builder, high, i64, ""), sticky, "");

			// Scaling by an exact power of two restores the exponent without rounding the significand again.
			const bool single   = LLVMGetTypeKind(target) == LLVMFloatTypeKind;
			const auto bits     = LLVMIntTypeInContext(context, single ? 32 : 64);
			const auto exponent = LLVMBuildAdd(builder, LLVMBuildTrunc(builder, shift, bits, ""), integerConstant(bits, single ? 127 : 1023), "");
			const auto scale    = LLVMBuildBitCast(builder, LLVMBuildShl(builder, exponent, integerConstant(bits, single ? 23 : 52), ""), target, "");
			const auto result   = LLVMBuildFMul(builder, LLVMBuildSIToFP(builder, rounded, target, ""), scale, "");
			return negative ? LLVMBuildSelect(builder, negative, LLVMBuildFNeg(builder, result, ""), result, "") : result;
		}

		bool usesX87 (LLVMModuleRef module) {
			const std::string_view triple = LLVMGetTarget(module);
			const auto             arch   = triple.substr(0, triple.find('-'));
			return arch == "i386" || arch == "i486" || arch == "i586" || arch == "i686";
		}

		// A midpoint has its least significant set bit at half a binary64 ulp, even for subnormals.
		LLVMValueRef binary64Midpoint (LLVMModuleRef module, LLVMBuilderRef builder, LLVMValueRef wide) {
			const auto context = LLVMGetModuleContext(module);
			const auto i16 = LLVMInt16TypeInContext(context), i80 = LLVMIntTypeInContext(context, 80);
			auto       i64      = LLVMInt64TypeInContext(context);
			const auto bits     = LLVMBuildBitCast(builder, wide, i80, "");
			const auto signExp  = LLVMBuildTrunc(builder, LLVMBuildLShr(builder, bits, integerConstant(i80, 64), ""), i16, "");
			const auto exponent = LLVMBuildAnd(builder, signExp, integerConstant(i16, 0x7fff), "");
			// x87 has an explicit 64-bit significand and an exponent bias of 16383.
			const auto   minNormal     = integerConstant(i16, 16383 - 1022);
			const auto   lost          = LLVMBuildSub(builder, minNormal, exponent, "");
			const auto   subnormalBits = LLVMBuildSelect(builder, LLVMBuildICmp(builder, LLVMIntULT, exponent, minNormal, ""), lost, LLVMConstNull(i16), "");
			const auto   halfBit       = LLVMBuildAdd(builder, integerConstant(i16, 64 - 53 - 1), subnormalBits, "");
			const auto   cttz          = intrinsic(module, "llvm.cttz", &i64, 1);
			LLVMValueRef args[]        = { LLVMBuildTrunc(builder, bits, i64, ""), LLVMConstNull(LLVMInt1TypeInContext(context)) };
			const auto   zeros         = LLVMBuildCall2(builder, LLVMGlobalGetValueType(cttz), cttz, args, 2, "");
			const auto   midpoint      = LLVMBuildICmp(builder, LLVMIntEQ, LLVMBuildTrunc(builder, zeros, i16, ""), halfBit, "");
			return LLVMBuildAnd(builder, midpoint, LLVMBuildICmp(builder, LLVMIntULE, exponent, integerConstant(i16, 16383 + 1023), ""), "");
		}

		void buildX87Arithmetic (LLVMModuleRef module, LLVMValueRef function, LLVMOpcode opcode, const char *operation) {
			const auto context = LLVMGetModuleContext(module);
			const auto body    = std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)>(LLVMCreateBuilderInContext(context), LLVMDisposeBuilder);
			const auto builder = body.get();
			const auto entry   = LLVMAppendBasicBlockInContext(context, function, "entry");
			const auto tie     = LLVMAppendBasicBlockInContext(context, function, "midpoint");
			const auto done    = LLVMAppendBasicBlockInContext(context, function, "rounded");
			LLVMPositionBuilderAtEnd(builder, entry);
			const auto extended = LLVMX86FP80TypeInContext(context), target = LLVMDoubleTypeInContext(context);
			const auto left    = LLVMBuildFPExt(builder, LLVMGetParam(function, 0), extended, "");
			const auto right   = LLVMBuildFPExt(builder, LLVMGetParam(function, 1), extended, "");
			const auto wide    = LLVMBuildBinOp(builder, opcode, left, right, "");
			const auto rounded = LLVMBuildFPTrunc(builder, wide, target, "");
			LLVMBuildCondBr(builder, binary64Midpoint(module, builder, wide), tie, done);
			LLVMPositionBuilderAtEnd(builder, done);
			LLVMBuildRet(builder, rounded);

			// Re-evaluate toward the other binary64 neighbor. The result moves off the
			// midpoint only when the exact answer is on that side. Restore the caller's
			// rounding mode before narrowing, so an exact tie still rounds to even.
			LLVMPositionBuilderAtEnd(builder, tie);
			const auto call = [&] (std::string_view name, std::vector<LLVMTypeRef> types, std::vector<LLVMValueRef> args) {
				const auto fn = intrinsic(module, name, types.data(), static_cast<unsigned>(types.size()));
				return LLVMBuildCall2(builder, LLVMGlobalGetValueType(fn), fn, args.data(), static_cast<unsigned>(args.size()), "");
			};
			const auto metadata = [&] (std::string_view text) {
				return LLVMMetadataAsValue(context, LLVMMDStringInContext2(context, text.data(), text.size()));
			};
			const auto up   = LLVMBuildFCmp(builder, LLVMRealOLT, LLVMBuildFPExt(builder, rounded, extended, ""), wide, "");
			const auto mode = LLVMInt32TypeInContext(context);
			// LLVM uses the FLT_ROUNDS encodings for upward (2) and downward (3).
			const auto direction = LLVMBuildSelect(builder, up, integerConstant(mode, 2), integerConstant(mode, 3), "");
			const auto saved     = call("llvm.get.rounding", {}, {});
			call("llvm.set.rounding", {}, { direction });
			const auto dynamic = metadata("round.dynamic"), strict = metadata("fpexcept.strict");
			const auto directed = call(std::string("llvm.experimental.constrained.") + operation, { extended }, { left, right, dynamic, strict });
			call("llvm.set.rounding", {}, { saved });
			LLVMBuildRet(builder, call("llvm.experimental.constrained.fptrunc", { target, extended }, { directed, dynamic, strict }));
		}
	}

	LLVMTypeRef scalarType (LLVMContextRef context, cloth::TargetLayout layout, const cloth::ResolvedType &type) {
		if (type.parameter || !type.suffixes.empty()) return nullptr;
		if (type.declaration) {
			if (type.objectReference()) return LLVMInt64TypeInContext(context);
			return type.enumeration() ? LLVMInt32TypeInContext(context) : nullptr;
		}
		if (type.integer()) return LLVMIntTypeInContext(context, type.width ? type.width : layout.sizeBits);
		if (type == cloth::ResolvedType(cloth::KBoolean)) return LLVMInt8TypeInContext(context);
		if (type == cloth::ResolvedType(cloth::KCharacter)) return LLVMInt32TypeInContext(context);
		if (type == cloth::ResolvedType(cloth::KTypeinfo)) return LLVMPointerTypeInContext(context, 0);
		if (type.floating()) {
			switch (type.width) {
				case 16:
					return LLVMHalfTypeInContext(context);
				case 32:
					return LLVMFloatTypeInContext(context);
				case 64:
					return LLVMDoubleTypeInContext(context);
			}
		}
		return nullptr;
	}

	ScalarLowering::ScalarLowering (LLVMModuleRef module, LLVMBuilderRef builder, cloth::TargetLayout layout) :
	    mod_module(module),
	    ir_builder(builder),
	    tl_layout(layout) {
	}

	LLVMTypeRef ScalarLowering::type (const cloth::ResolvedType &resolved) const {
		return scalarType(LLVMGetModuleContext(mod_module), tl_layout, resolved);
	}

	LLVMValueRef scalarConstant (LLVMTypeRef type, const cloth::NumericConstant &value) {
		if (const double *d_real = std::get_if<double>(&value)) return LLVMConstReal(type, *d_real);
		const auto &ic_value = std::get<cloth::IntegerConstant>(value);
		// Cloth stores little-endian 32-bit magnitude words. LLVM consumes little-endian 64-bit limbs.
		std::vector<std::uint64_t> v_words((ic_value.magnitude.size() + 1) / 2);
		for (std::size_t st_index = 0; st_index < ic_value.magnitude.size(); ++st_index)
			v_words[st_index / 2] |= static_cast<std::uint64_t>(ic_value.magnitude[st_index]) << (32 * (st_index % 2));
		const LLVMValueRef ir_value = LLVMConstIntOfArbitraryPrecision(type, static_cast<unsigned>(v_words.size()), v_words.data());
		return ic_value.negative ? LLVMConstNeg(ir_value) : ir_value;
	}

	LLVMValueRef namedConstant (LLVMModuleRef module, LLVMTypeRef type, const cloth::ConstantValue &value) {
		if (const auto *text = std::get_if<std::string>(&value)) return string_value::constant(module, *text);
		if (const auto *range = std::get_if<cloth::RangeConstant>(&value)) {
			const LLVMTypeRef endpoint = LLVMStructGetTypeAtIndex(type, 0);
			LLVMValueRef      fields[] = { scalarConstant(endpoint, range->lower), scalarConstant(endpoint, range->upper),
			                               LLVMConstInt(LLVMStructGetTypeAtIndex(type, 2), range->upperInclusive, false) };
			return LLVMConstNamedStruct(type, fields, 3);
		}
		return scalarConstant(type, std::get<cloth::NumericConstant>(value));
	}

	LLVMValueRef ScalarLowering::predicate (LLVMValueRef integer) const {
		return LLVMBuildICmp(ir_builder, LLVMIntNE, integer, LLVMConstNull(LLVMTypeOf(integer)), "");
	}

	LLVMValueRef ScalarLowering::boolean (LLVMValueRef predicate) const {
		return LLVMBuildZExt(ir_builder, predicate, LLVMInt8TypeInContext(LLVMGetModuleContext(mod_module)), "");
	}

	LLVMValueRef ScalarLowering::roundFloat (LLVMValueRef value) const {
		const LLVMTypeRef ty_value = LLVMTypeOf(value);
		if (tl_layout.sizeBits != 32 || LLVMIsConstant(value) || LLVMGetTypeKind(ty_value) == LLVMHalfTypeKind || !usesX87(mod_module)) return value;
		// x87 can keep binary32 and binary64 values in extended precision across operations and calls.
		const LLVMValueRef slot = allocateEntrySlot(ir_builder, ty_value);
		LLVMBuildStore(ir_builder, value, slot);
		const LLVMValueRef rounded = LLVMBuildLoad2(ir_builder, ty_value, slot, "");
		LLVMSetVolatile(rounded, true);
		return rounded;
	}

	LLVMValueRef ScalarLowering::basicFloat (LLVMOpcode opcode, const char *operation, LLVMValueRef left, LLVMValueRef right) const {
		const auto compute = LLVMTypeOf(left);
		if (tl_layout.sizeBits != 32 || LLVMGetTypeKind(compute) != LLVMDoubleTypeKind || (LLVMIsConstant(left) && LLVMIsConstant(right)) ||
		    !usesX87(mod_module))
			return LLVMBuildBinOp(ir_builder, opcode, left, right, "");
		const auto name = std::string("cloth.fp64.") + operation;
		auto       fn   = LLVMGetNamedFunction(mod_module, name.c_str());
		if (!fn) {
			LLVMTypeRef params[] = { compute, compute };
			fn                   = LLVMAddFunction(mod_module, name.c_str(), LLVMFunctionType(compute, params, 2, false));
			LLVMSetLinkage(fn, LLVMInternalLinkage);
			const auto strict = LLVMGetEnumAttributeKindForName("strictfp", 8);
			LLVMAddAttributeAtIndex(fn, LLVMAttributeFunctionIndex, LLVMCreateEnumAttribute(LLVMGetModuleContext(mod_module), strict, 0));
			buildX87Arithmetic(mod_module, fn, opcode, operation);
		}
		LLVMValueRef args[] = { left, right };
		return LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn), fn, args, 2, "");
	}

	// The x86 toolchains use different calling conventions for half-conversion libcalls.
	// Encode/decode IEEE binary16 in the module so calls, locals and casts share one representation.
	LLVMValueRef ScalarLowering::convertHalf (LLVMValueRef value) const {
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
		const bool           b_extend    = LLVMGetTypeKind(LLVMTypeOf(value)) == LLVMHalfTypeKind;
		const LLVMTypeRef    ty_result   = b_extend ? LLVMFloatTypeInContext(ctx_context) : LLVMHalfTypeInContext(ctx_context);
		if (!b_extend) value = LLVMBuildFPCast(ir_builder, value, LLVMDoubleTypeInContext(ctx_context), "");
		if (LLVMIsAConstantFP(value)) return LLVMBuildFPCast(ir_builder, value, ty_result, "");

		const char  *s_name     = b_extend ? "cloth.fp16.extend" : "cloth.fp16.round";
		LLVMValueRef fn_convert = LLVMGetNamedFunction(mod_module, s_name);
		if (!fn_convert) {
			LLVMTypeRef ty_input = LLVMTypeOf(value);
			fn_convert           = LLVMAddFunction(mod_module, s_name, LLVMFunctionType(ty_result, &ty_input, 1, false));
			LLVMSetLinkage(fn_convert, LLVMInternalLinkage);
			const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> ir_body(LLVMCreateBuilderInContext(ctx_context), LLVMDisposeBuilder);
			LLVMPositionBuilderAtEnd(ir_body.get(), LLVMAppendBasicBlockInContext(ctx_context, fn_convert, "entry"));
			const ScalarLowering sl_body(mod_module, ir_body.get(), tl_layout);
			const LLVMValueRef   ir_input = LLVMGetParam(fn_convert, 0);
			LLVMBuildRet(ir_body.get(), b_extend ? sl_body.extendHalf(ir_input) : sl_body.roundHalf(ir_input));
		}
		return LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_convert), fn_convert, &value, 1, "");
	}

	LLVMValueRef ScalarLowering::extendHalf (LLVMValueRef value) const {
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
		const LLVMTypeRef    ty_i32 = LLVMInt32TypeInContext(ctx_context), ty_float = LLVMFloatTypeInContext(ctx_context);
		const LLVMValueRef   ir_bits = LLVMBuildZExt(ir_builder, LLVMBuildBitCast(ir_builder, value, LLVMInt16TypeInContext(ctx_context), ""), ty_i32, "");
		const LLVMValueRef   ir_sign =
		    LLVMBuildShl(ir_builder, LLVMBuildAnd(ir_builder, ir_bits, integerConstant(ty_i32, 0x8000), ""), integerConstant(ty_i32, 16), "");
		const LLVMValueRef ir_abs      = LLVMBuildAnd(ir_builder, ir_bits, integerConstant(ty_i32, 0x7fff), "");
		const LLVMValueRef ir_fraction = LLVMBuildAnd(ir_builder, ir_abs, integerConstant(ty_i32, 0x3ff), "");
		const LLVMValueRef ir_normal =
		    LLVMBuildAdd(ir_builder, LLVMBuildShl(ir_builder, ir_abs, integerConstant(ty_i32, 13), ""), integerConstant(ty_i32, (127 - 15) << 23), "");
		const LLVMValueRef ir_special =
		    LLVMBuildOr(ir_builder, LLVMBuildShl(ir_builder, ir_fraction, integerConstant(ty_i32, 13), ""), integerConstant(ty_i32, 0x7f800000), "");
		// A subnormal is exactly its fraction times 2^-24, including zero.
		const LLVMValueRef ir_small = LLVMBuildFMul(ir_builder, LLVMBuildUIToFP(ir_builder, ir_fraction, ty_float, ""), LLVMConstReal(ty_float, 0x1p-24), "");
		LLVMValueRef       ir_result =
		    LLVMBuildSelect(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntUGE, ir_abs, integerConstant(ty_i32, 0x7c00), ""), ir_special, ir_normal, "");
		const LLVMValueRef ir_smallBits = LLVMBuildBitCast(ir_builder, ir_small, ty_i32, "");
		ir_result = LLVMBuildSelect(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntULT, ir_abs, integerConstant(ty_i32, 0x400), ""), ir_smallBits, ir_result, "");
		return LLVMBuildBitCast(ir_builder, LLVMBuildOr(ir_builder, ir_sign, ir_result, ""), ty_float, "");
	}

	LLVMValueRef ScalarLowering::roundHalf (LLVMValueRef value) const {
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
		const LLVMTypeRef    ty_i64      = LLVMInt64TypeInContext(ctx_context);
		const LLVMValueRef   ir_bits = LLVMBuildBitCast(ir_builder, LLVMBuildFPCast(ir_builder, value, LLVMDoubleTypeInContext(ctx_context), ""), ty_i64, "");
		const LLVMValueRef   ir_sign =
		    LLVMBuildAnd(ir_builder, LLVMBuildLShr(ir_builder, ir_bits, integerConstant(ty_i64, 48), ""), integerConstant(ty_i64, 0x8000), "");
		const LLVMValueRef ir_exp =
		    LLVMBuildAnd(ir_builder, LLVMBuildLShr(ir_builder, ir_bits, integerConstant(ty_i64, 52), ""), integerConstant(ty_i64, 0x7ff), "");
		const LLVMValueRef ir_fraction    = LLVMBuildAnd(ir_builder, ir_bits, integerConstant(ty_i64, (UINT64_C(1) << 52) - 1), "");
		const LLVMValueRef ir_significand = LLVMBuildOr(ir_builder, ir_fraction, integerConstant(ty_i64, UINT64_C(1) << 52), "");
		// Normal results discard 42 fraction bits. Subnormals discard up to eleven more.
		constexpr unsigned U_MIN_NORMAL = 1023 - 14, U_HALF_SUBNORMAL = 1023 - 25;
		const LLVMValueRef ir_normal  = LLVMBuildICmp(ir_builder, LLVMIntUGE, ir_exp, integerConstant(ty_i64, U_MIN_NORMAL), "");
		const LLVMValueRef ir_tiny    = LLVMBuildICmp(ir_builder, LLVMIntULT, ir_exp, integerConstant(ty_i64, U_HALF_SUBNORMAL), "");
		LLVMValueRef       ir_clamped = LLVMBuildSelect(ir_builder, ir_tiny, integerConstant(ty_i64, U_HALF_SUBNORMAL), ir_exp, "");
		ir_clamped                    = LLVMBuildSelect(ir_builder, ir_normal, integerConstant(ty_i64, U_MIN_NORMAL), ir_clamped, "");
		const LLVMValueRef ir_shift   = LLVMBuildSub(ir_builder, integerConstant(ty_i64, 42 + U_MIN_NORMAL), ir_clamped, "");
		const LLVMValueRef ir_lastBit = LLVMBuildAnd(ir_builder, LLVMBuildLShr(ir_builder, ir_significand, ir_shift, ""), integerConstant(ty_i64, 1), "");
		const LLVMValueRef ir_halfway =
		    LLVMBuildShl(ir_builder, integerConstant(ty_i64, 1), LLVMBuildSub(ir_builder, ir_shift, integerConstant(ty_i64, 1), ""), "");
		const LLVMValueRef ir_bias    = LLVMBuildAdd(ir_builder, LLVMBuildSub(ir_builder, ir_halfway, integerConstant(ty_i64, 1), ""), ir_lastBit, "");
		const LLVMValueRef ir_rounded = LLVMBuildLShr(ir_builder, LLVMBuildAdd(ir_builder, ir_significand, ir_bias, ""), ir_shift, "");
		const LLVMValueRef ir_exponentBits =
		    LLVMBuildShl(ir_builder, LLVMBuildSub(ir_builder, ir_exp, integerConstant(ty_i64, U_MIN_NORMAL), ""), integerConstant(ty_i64, 10), "");
		LLVMValueRef ir_abs = LLVMBuildAdd(ir_builder, ir_rounded, LLVMBuildSelect(ir_builder, ir_normal, ir_exponentBits, integerConstant(ty_i64, 0), ""), "");
		ir_abs              = LLVMBuildSelect(ir_builder, ir_tiny, integerConstant(ty_i64, 0), ir_abs, "");
		ir_abs              = LLVMBuildSelect(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntUGT, ir_exp, integerConstant(ty_i64, 1023 + 15), ""),
		                                      integerConstant(ty_i64, 0x7c00), ir_abs, "");
		const LLVMValueRef ir_hasFraction = predicate(ir_fraction);
		const LLVMValueRef ir_nan =
		    LLVMBuildAnd(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntEQ, ir_exp, integerConstant(ty_i64, 0x7ff), ""), ir_hasFraction, "");
		ir_abs                         = LLVMBuildSelect(ir_builder, ir_nan, integerConstant(ty_i64, 0x7e00), ir_abs, "");
		const LLVMValueRef ir_halfBits = LLVMBuildTrunc(ir_builder, LLVMBuildOr(ir_builder, ir_sign, ir_abs, ""), LLVMInt16TypeInContext(ctx_context), "");
		return LLVMBuildBitCast(ir_builder, ir_halfBits, LLVMHalfTypeInContext(ctx_context), "");
	}

	void ScalarLowering::failIf (LLVMValueRef condition, FailureDeclaration declareFailure) const {
		if (LLVMIsNull(condition)) return;
		const LLVMContextRef    ctx_context = LLVMGetModuleContext(mod_module);
		const LLVMValueRef      fn_function = LLVMGetBasicBlockParent(LLVMGetInsertBlock(ir_builder));
		const LLVMBasicBlockRef bb_failure  = LLVMAppendBasicBlockInContext(ctx_context, fn_function, "failure");
		const LLVMBasicBlockRef bb_valid    = LLVMAppendBasicBlockInContext(ctx_context, fn_function, "valid");
		LLVMBuildCondBr(ir_builder, condition, bb_failure, bb_valid);
		LLVMPositionBuilderAtEnd(ir_builder, bb_failure);
		const LLVMValueRef fn_failure = declareFailure(mod_module);
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_failure), fn_failure, nullptr, 0, "");
		LLVMBuildUnreachable(ir_builder);
		LLVMPositionBuilderAtEnd(ir_builder, bb_valid);
	}

	void ScalarLowering::requireValidIndex (LLVMValueRef valid) const {
		failIf(LLVMBuildIsNull(ir_builder, valid, ""), declareArrayIndexOutOfBounds);
	}

	void ScalarLowering::guardDivisor (LLVMValueRef dividend, LLVMValueRef divisor, bool isUnsigned) const {
		const LLVMTypeRef ty_integer = LLVMTypeOf(divisor);
		failIf(LLVMBuildICmp(ir_builder, LLVMIntEQ, divisor, LLVMConstNull(ty_integer), ""), declareDivideByZero);
		if (isUnsigned) return;
		const LLVMValueRef ir_minusOne = LLVMBuildICmp(ir_builder, LLVMIntEQ, divisor, LLVMConstAllOnes(ty_integer), "");
		if (LLVMIsNull(ir_minusOne)) return;
		const LLVMValueRef ir_shift = LLVMConstInt(ty_integer, LLVMGetIntTypeWidth(ty_integer) - 1, false);
		const LLVMValueRef ir_min   = LLVMBuildShl(ir_builder, LLVMConstInt(ty_integer, 1, false), ir_shift, "");
		failIf(LLVMBuildAnd(ir_builder, ir_minusOne, LLVMBuildICmp(ir_builder, LLVMIntEQ, dividend, ir_min, ""), ""), declareSignedDivisionOverflow);
	}

	LLVMValueRef ScalarLowering::checkedArrayIndex (LLVMValueRef index, bool isUnsigned, std::uint64_t length) const {
		const unsigned u_width = std::max(1u, static_cast<unsigned>(std::bit_width(length)));
		return checkedArrayIndex(index, isUnsigned, integerConstant(LLVMIntTypeInContext(LLVMGetModuleContext(mod_module), u_width), length));
	}

	LLVMValueRef ScalarLowering::checkedArrayIndex (LLVMValueRef index, bool isUnsigned, LLVMValueRef length) const {
		const LLVMValueRef checked = checkedBelow(index, isUnsigned, length, declareArrayIndexOutOfBounds);
		return LLVMBuildIntCast2(ir_builder, checked, type(cloth::ResolvedType(cloth::KUsize)), false, "");
	}

	LLVMValueRef ScalarLowering::checkedBelow (LLVMValueRef value, bool isUnsigned, LLVMValueRef limit, FailureDeclaration failure) const {
		// Preserve every value bit and leave a sign bit above the limit so negative values compare out of range.
		const unsigned     u_bits   = std::max(LLVMGetIntTypeWidth(LLVMTypeOf(value)), LLVMGetIntTypeWidth(LLVMTypeOf(limit)) + !isUnsigned);
		const LLVMTypeRef  ty_check = LLVMIntTypeInContext(LLVMGetModuleContext(mod_module), u_bits);
		const LLVMValueRef checked  = LLVMBuildIntCast2(ir_builder, value, ty_check, !isUnsigned, "");
		const LLVMValueRef upper    = LLVMBuildIntCast2(ir_builder, limit, ty_check, false, "");
		failIf(LLVMBuildICmp(ir_builder, LLVMIntUGE, checked, upper, ""), failure);
		return checked;
	}

	void ScalarLowering::checkArrayLength (LLVMValueRef length, std::uint64_t expected) const {
		failIf(LLVMBuildICmp(ir_builder, LLVMIntNE, length, integerConstant(LLVMTypeOf(length), expected), ""), declareArrayLengthMismatch);
	}

	LLVMValueRef ScalarLowering::nonFinite (LLVMValueRef value, unsigned width) const {
		const LLVMTypeRef ty_bits = LLVMIntTypeInContext(LLVMGetModuleContext(mod_module), width);
		// In each IEEE format, positive infinity has just the exponent bits set.
		const LLVMValueRef ir_exponentMask = LLVMConstBitCast(LLVMConstReal(LLVMTypeOf(value), std::numeric_limits<double>::infinity()), ty_bits);
		const LLVMValueRef ir_bits         = LLVMBuildBitCast(ir_builder, value, ty_bits, "");
		return LLVMBuildICmp(ir_builder, LLVMIntEQ, LLVMBuildAnd(ir_builder, ir_bits, ir_exponentMask, ""), ir_exponentMask, "");
	}

	void ScalarLowering::checkFiniteRangeBounds (LLVMValueRef start, LLVMValueRef end, unsigned width) const {
		const LLVMValueRef ir_badStart = nonFinite(start, width);
		const LLVMValueRef ir_badEnd   = nonFinite(end, width);
		failIf(LLVMBuildOr(ir_builder, ir_badStart, ir_badEnd, ""), declareNonFiniteRangeEndpoint);
	}

	LLVMValueRef ScalarLowering::withinRangeEnd (LLVMValueRef value, LLVMValueRef end, LLVMValueRef inclusive, const cloth::ResolvedType &type) const {
		if (LLVMIsAConstantInt(inclusive)) return compare(LLVMIsNull(inclusive) ? cloth::OLess : cloth::OLessEqual, value, end, type);
		const LLVMValueRef ir_before = compare(cloth::OLess, value, end, type);
		const LLVMValueRef ir_atEnd  = compare(cloth::OEqual, value, end, type);
		return LLVMBuildOr(ir_builder, ir_before, LLVMBuildAnd(ir_builder, inclusive, ir_atEnd, ""), "");
	}

	RangeStep ScalarLowering::rangeStep (cloth::Operator op, LLVMValueRef current, LLVMValueRef amount, const cloth::ResolvedType &type) const {
		const LLVMValueRef ir_true = LLVMConstAllOnes(LLVMInt1TypeInContext(LLVMGetModuleContext(mod_module)));
		const bool         unitStep = op == cloth::OPlusPlus || op == cloth::OMinusMinus;
		if (unitStep) {
			const LLVMTypeRef ty_counter = LLVMTypeOf(current);
			amount                       = type.floating() ? LLVMConstReal(ty_counter, 1.0) : LLVMConstInt(ty_counter, 1, false);
		}
		if (type.floating()) {
			amount = roundFloat(amount);
			failIf(nonFinite(amount, type.width), declareNonFiniteRangeStep);
			if (op == cloth::OAssign) return { .value = amount, .representable = ir_true };
			if (unitStep) op = op == cloth::OPlusPlus ? cloth::OPlus : cloth::OMinus;
			return { .value = binary(op, current, amount, type), .representable = ir_true };
		}
		std::string_view   sv_intrinsic;
		switch (op) {
			case cloth::OAssign:
				return { .value = amount, .representable = ir_true };
			case cloth::OPlusPlus:
			case cloth::OMinusMinus: {
				// Postfix steps mean one mathematical unit even for a signed one-bit counter.
				const bool         b_decrement = op == cloth::OMinusMinus;
				const LLVMValueRef ir_next     = binary(b_decrement ? cloth::OMinus : cloth::OPlus, current, amount, type);
				return { .value = ir_next, .representable = compare(b_decrement ? cloth::OLess : cloth::OGreater, ir_next, current, type) };
			}
			case cloth::OPlus:
				sv_intrinsic = type.unsignedInteger() ? "llvm.uadd.with.overflow" : "llvm.sadd.with.overflow";
				break;
			case cloth::OMinus:
				sv_intrinsic = type.unsignedInteger() ? "llvm.usub.with.overflow" : "llvm.ssub.with.overflow";
				break;
			case cloth::OMul:
				if (LLVMGetIntTypeWidth(LLVMTypeOf(current)) > tl_layout.sizeBits) return wideRangeProduct(current, amount, type.unsignedInteger());
				sv_intrinsic = type.unsignedInteger() ? "llvm.umul.with.overflow" : "llvm.smul.with.overflow";
				break;
			case cloth::ODiv:
			case cloth::OMod:
				return { .value = rangeDivision(op, current, amount, type), .representable = ir_true };
			default:
				throw std::logic_error("Invalid built-in integer range step");
		}
		LLVMTypeRef        ty_integer = LLVMTypeOf(current);
		const LLVMValueRef fn_update  = intrinsic(mod_module, sv_intrinsic, &ty_integer, 1);
		LLVMValueRef       v_args[]   = { current, amount };
		const LLVMValueRef ir_update  = LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_update), fn_update, v_args, 2, "");
		return { .value         = LLVMBuildExtractValue(ir_builder, ir_update, 0, ""),
		         .representable = LLVMBuildNot(ir_builder, LLVMBuildExtractValue(ir_builder, ir_update, 1, ""), "") };
	}

	RangeStep ScalarLowering::wideRangeProduct (LLVMValueRef left, LLVMValueRef right, bool isUnsigned) const {
		// Twice the operand width holds the exact product. Multiply in a loop to avoid unrolling every pair of words.
		const LLVMTypeRef    ty_counter  = LLVMTypeOf(left);
		const unsigned       u_words     = (2 * LLVMGetIntTypeWidth(ty_counter) + 31) / 32;
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
		const LLVMTypeRef    ty_wide     = LLVMIntTypeInContext(ctx_context, u_words * 32);
		const LLVMValueRef   ir_left     = wordOperandSlot(ir_builder, left, ty_wide, isUnsigned);
		const LLVMValueRef   ir_right    = wordOperandSlot(ir_builder, right, ty_wide, isUnsigned);
		const LLVMValueRef   ir_product  = allocateEntrySlot(ir_builder, ty_wide);
		const LLVMValueRef   fn_multiply = declareMultiplyWords(mod_module);
		LLVMValueRef         v_args[]    = { ir_product, ir_left, ir_right, integerConstant(LLVMInt32TypeInContext(ctx_context), u_words) };
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_multiply), fn_multiply, v_args, 4, "");
		const LLVMValueRef ir_exact    = LLVMBuildLoad2(ir_builder, ty_wide, ir_product, "");
		const LLVMValueRef ir_value    = LLVMBuildTrunc(ir_builder, ir_exact, ty_counter, "");
		const LLVMValueRef ir_extended = LLVMBuildIntCast2(ir_builder, ir_value, ty_wide, !isUnsigned, "");
		return { .value = ir_value, .representable = LLVMBuildICmp(ir_builder, LLVMIntEQ, ir_exact, ir_extended, "") };
	}

	LLVMValueRef ScalarLowering::rangeDivision (cloth::Operator op, LLVMValueRef dividend, LLVMValueRef divisor, const cloth::ResolvedType &type) const {
		const LLVMTypeRef ty_counter = LLVMTypeOf(dividend);
		const unsigned    u_width    = LLVMGetIntTypeWidth(ty_counter);
		if (u_width <= tl_layout.sizeBits) return binary(op, dividend, divisor, type);

		const bool b_unsigned = type.unsignedInteger();
		guardDivisor(dividend, divisor, b_unsigned);
		const LLVMContextRef ctx_context  = LLVMGetModuleContext(mod_module);
		const unsigned       u_words      = (u_width + 31) / 32;
		const LLVMTypeRef    ty_buffer    = LLVMIntTypeInContext(ctx_context, 32 * u_words);
		const LLVMTypeRef    ty_word      = LLVMInt32TypeInContext(ctx_context);
		const LLVMValueRef   ir_quotient  = wordOperandSlot(ir_builder, dividend, ty_buffer, b_unsigned);
		const LLVMValueRef   ir_divisor   = wordOperandSlot(ir_builder, divisor, ty_buffer, b_unsigned);
		const LLVMValueRef   ir_remainder = allocateEntrySlot(ir_builder, ty_buffer);
		const LLVMValueRef   fn_divmod    = declareDivideWords(mod_module);
		LLVMValueRef         v_args[]     = { ir_quotient, ir_divisor, ir_remainder, integerConstant(ty_word, u_words), integerConstant(ty_word, !b_unsigned) };
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_divmod), fn_divmod, v_args, 5, "");
		const LLVMValueRef ir_result = op == cloth::OMod ? ir_remainder : ir_quotient;
		return LLVMBuildIntCast2(ir_builder, LLVMBuildLoad2(ir_builder, ty_buffer, ir_result, ""), ty_counter, !b_unsigned, "");
	}

	void ScalarLowering::guardRangeProgress (LLVMValueRef unchanged, LLVMValueRef canContinue) const {
		if (!LLVMIsNull(unchanged)) failIf(LLVMBuildAnd(ir_builder, unchanged, canContinue, ""), declareStalledRange);
	}

	LLVMValueRef ScalarLowering::floatToInteger (LLVMValueRef value, LLVMTypeRef target, bool isUnsigned) const {
		// fpto[su]i truncates toward zero. Check the open interval around the representable integers before emitting it.
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
		const LLVMTypeRef    ty_double   = LLVMDoubleTypeInContext(ctx_context);
		const LLVMValueRef   ir_wide     = LLVMBuildFPCast(ir_builder, value, ty_double, "");
		const unsigned       u_width     = LLVMGetIntTypeWidth(target);
		const double         d_upper     = std::ldexp(1., static_cast<int>(u_width) - !isUnsigned);
		const double         d_minimum   = isUnsigned ? 0. : -d_upper;
		const double         d_lower     = d_minimum - 1.;
		// At large widths the extra unit rounds away. An infinite bound must still exclude infinities.
		const LLVMRealPredicate p_lower  = d_lower == d_minimum && std::isfinite(d_lower) ? LLVMRealOGE : LLVMRealOGT;
		const LLVMValueRef      ir_lower = LLVMBuildFCmp(ir_builder, p_lower, ir_wide, LLVMConstReal(ty_double, d_lower), "");
		const LLVMValueRef      ir_upper = LLVMBuildFCmp(ir_builder, LLVMRealOLT, ir_wide, LLVMConstReal(ty_double, d_upper), "");
		failIf(LLVMBuildNot(ir_builder, LLVMBuildAnd(ir_builder, ir_lower, ir_upper, ""), ""), declareInvalidFloatToInteger);
		if (u_width <= 2 * tl_layout.sizeBits)
			return isUnsigned ? LLVMBuildFPToUI(ir_builder, value, target, "") : LLVMBuildFPToSI(ir_builder, value, target, "");

		// Beyond the target's conversion helpers, keep the sign and all 53 significand bits
		// in a binary64 value small enough for fptosi i64, then restore the excess exponent by shifting.
		const LLVMTypeRef  ty_i64          = LLVMInt64TypeInContext(ctx_context);
		const LLVMValueRef ir_bits         = LLVMBuildBitCast(ir_builder, ir_wide, ty_i64, "");
		const LLVMValueRef ir_fractionBits = integerConstant(ty_i64, 52);
		const LLVMValueRef ir_exp    = LLVMBuildAnd(ir_builder, LLVMBuildLShr(ir_builder, ir_bits, ir_fractionBits, ""), integerConstant(ty_i64, 0x7ff), "");
		const LLVMValueRef ir_limit  = integerConstant(ty_i64, 1023 + 52);
		const LLVMValueRef ir_excess       = LLVMBuildSub(ir_builder, ir_exp, ir_limit, "");
		const LLVMValueRef ir_shift =
		    LLVMBuildSelect(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntUGT, ir_exp, ir_limit, ""), ir_excess, LLVMConstNull(ty_i64), "");
		const LLVMValueRef ir_scaled = LLVMBuildSub(ir_builder, ir_bits, LLVMBuildShl(ir_builder, ir_shift, ir_fractionBits, ""), "");
		const LLVMValueRef ir_int    = LLVMBuildFPToSI(ir_builder, LLVMBuildBitCast(ir_builder, ir_scaled, ty_double, ""), ty_i64, "");
		// Every finite binary64 value fits in a signed 1025-bit integer.
		const LLVMTypeRef  ty_work = LLVMIntTypeInContext(ctx_context, std::min(u_width, 1025u));
		const LLVMValueRef ir_distance = LLVMBuildZExt(ir_builder, ir_shift, ty_work, "");
		const LLVMValueRef ir_result   = LLVMBuildShl(ir_builder, LLVMBuildSExt(ir_builder, ir_int, ty_work, ""), ir_distance, "");
		return LLVMBuildIntCast2(ir_builder, ir_result, target, !isUnsigned, "");
	}

	LLVMValueRef ScalarLowering::convert (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination) const {
		if (destination.convertsIntegerToBool(source)) return boolean(predicate(value));
		const LLVMTypeRef ty_target = type(destination);
		if (LLVMTypeOf(value) == ty_target) return value;
		if (source.floating()) {
			if (source.width == 16) value = convertHalf(value);
			if (destination.floating()) return destination.width == 16 ? convertHalf(value) : LLVMBuildFPCast(ir_builder, value, ty_target, "");
			return floatToInteger(value, ty_target, destination.unsignedInteger());
		}
		if (destination.floating()) {
			const LLVMTypeRef  ty_compute = destination.width == 16 ? LLVMFloatTypeInContext(LLVMGetModuleContext(mod_module)) : ty_target;
			const unsigned     width      = LLVMGetIntTypeWidth(LLVMTypeOf(value));
			LLVMValueRef       ir_float;
			if (tl_layout.sizeBits == 32 && width > 64 && width <= 128)
				ir_float = wideIntegerToFloat(mod_module, ir_builder, value, source.unsignedInteger(), ty_compute);
			else
				ir_float = source.unsignedInteger() ? LLVMBuildUIToFP(ir_builder, value, ty_compute, "") : LLVMBuildSIToFP(ir_builder, value, ty_compute, "");
			// x87 integer loads can retain bits that the declared float cannot represent.
			const unsigned precision = destination.width == 64 ? 53 : 24;
			if (width > precision + !source.unsignedInteger()) ir_float = roundFloat(ir_float);
			return destination.width == 16 ? convertHalf(ir_float) : ir_float;
		}
		return LLVMBuildIntCast2(ir_builder, value, ty_target, source.integer() && !source.unsignedInteger(), "");
	}

	LLVMValueRef ScalarLowering::checkedCast (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination,
	                                          const cloth::ExpressionInfo &cast) const {
		if (cast.invalidNumericCast) {
			failIf(LLVMConstAllOnes(LLVMInt1TypeInContext(LLVMGetModuleContext(mod_module))), declareInvalidFloatToInteger);
			return LLVMConstNull(type(destination));
		}
		// A tag cast reads the selected case. The checker also tracks its ordinal for bounds and array indices.
		if (!source.enumeration() && !std::holds_alternative<std::monostate>(cast.numericConstant))
			return scalarConstant(type(destination), cast.numericConstant);
		return convert(value, source, destination);
	}

	LLVMValueRef ScalarLowering::integerPower (LLVMValueRef base, LLVMValueRef exponent, bool isUnsigned) const {
		const LLVMTypeRef  ty_integer = LLVMTypeOf(base);
		const LLVMValueRef ir_zero = LLVMConstNull(ty_integer), ir_one = LLVMConstInt(ty_integer, 1, false);
		if (!isUnsigned) failIf(LLVMBuildICmp(ir_builder, LLVMIntSLT, exponent, ir_zero, ""), declareNegativeIntegerExponent);
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mod_module);
		LLVMBasicBlockRef    bb_start    = LLVMGetInsertBlock(ir_builder);
		const LLVMValueRef   fn_function = LLVMGetBasicBlockParent(bb_start);
		LLVMBasicBlockRef    bb_loop     = LLVMAppendBasicBlockInContext(ctx_context, fn_function, "pow.loop");
		LLVMBasicBlockRef    bb_step     = LLVMAppendBasicBlockInContext(ctx_context, fn_function, "pow.step");
		LLVMBasicBlockRef    bb_end      = LLVMAppendBasicBlockInContext(ctx_context, fn_function, "pow.end");
		LLVMBuildBr(ir_builder, bb_loop);
		LLVMPositionBuilderAtEnd(ir_builder, bb_loop);
		const LLVMValueRef ir_product = LLVMBuildPhi(ir_builder, ty_integer, ""), ir_factor = LLVMBuildPhi(ir_builder, ty_integer, ""),
		                   ir_remaining = LLVMBuildPhi(ir_builder, ty_integer, "");
		LLVMValueRef       ir_initial   = ir_one;
		LLVMAddIncoming(ir_product, &ir_initial, &bb_start, 1);
		LLVMAddIncoming(ir_factor, &base, &bb_start, 1);
		LLVMAddIncoming(ir_remaining, &exponent, &bb_start, 1);
		LLVMBuildCondBr(ir_builder, predicate(ir_remaining), bb_step, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_step);
		// Repeated squaring uses wrapping multiplication at the checked width.
		// Sequence builder calls explicitly so C++ argument evaluation order cannot change the bootstrap IR.
		const LLVMValueRef ir_multiplied  = LLVMBuildMul(ir_builder, ir_product, ir_factor, "");
		const LLVMValueRef ir_odd         = predicate(LLVMBuildAnd(ir_builder, ir_remaining, ir_one, ""));
		LLVMValueRef       ir_nextProduct = LLVMBuildSelect(ir_builder, ir_odd, ir_multiplied, ir_product, "");
		LLVMValueRef ir_nextFactor  = LLVMBuildMul(ir_builder, ir_factor, ir_factor, "");
		// Shifting an i1 by one is poison. Its only remaining exponent bit has just been consumed.
		LLVMValueRef ir_nextExponent = LLVMGetIntTypeWidth(ty_integer) == 1 ? ir_zero : LLVMBuildLShr(ir_builder, ir_remaining, ir_one, "");
		LLVMAddIncoming(ir_product, &ir_nextProduct, &bb_step, 1);
		LLVMAddIncoming(ir_factor, &ir_nextFactor, &bb_step, 1);
		LLVMAddIncoming(ir_remaining, &ir_nextExponent, &bb_step, 1);
		LLVMBuildBr(ir_builder, bb_loop);
		LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		return ir_product;
	}

	LLVMValueRef ScalarLowering::compare (cloth::Operator op, LLVMValueRef left, LLVMValueRef right, const cloth::ResolvedType &operandType) const {
		if (operandType.nullable()) {
			if (op != cloth::OEqual && op != cloth::ONotEqual) throw std::logic_error("Invalid nullable scalar comparison");
			const LLVMValueRef ir_rightPayload  = nullable::payload(ir_builder, right);
			const LLVMValueRef ir_leftPayload   = nullable::payload(ir_builder, left);
			const LLVMValueRef ir_payloadsEqual = compare(cloth::OEqual, ir_leftPayload, ir_rightPayload, operandType.element());
			const LLVMValueRef ir_equal = nullable::equal(ir_builder, left, right, ir_payloadsEqual);
			return op == cloth::ONotEqual ? LLVMBuildNot(ir_builder, ir_equal, "") : ir_equal;
		}
		if (operandType.floating()) {
			if (operandType.width == 16) {
				left  = convertHalf(left);
				right = convertHalf(right);
			}
			return LLVMBuildFCmp(ir_builder, floatPredicate(op), left, right, "");
		}
		if (operandType == cloth::ResolvedType(cloth::KBoolean)) {
			left  = predicate(left);
			right = predicate(right);
		}
		return LLVMBuildICmp(ir_builder, integerPredicate(op, operandType.unsignedInteger()), left, right, "");
	}

	LLVMValueRef ScalarLowering::binary (cloth::Operator op, LLVMValueRef left, LLVMValueRef right, const cloth::ResolvedType &operandType) const {
		if (cloth::isComparison(op)) return boolean(compare(op, left, right, operandType));
		if (operandType.floating()) {
			// The checker computes half arithmetic in single precision, then rounds the result to half.
			if (operandType.width == 16) {
				left  = convertHalf(left);
				right = convertHalf(right);
			}
			LLVMTypeRef  ty_compute = LLVMTypeOf(left);
			LLVMValueRef ir_result  = nullptr;
			switch (op) {
				case cloth::OPlus:
					ir_result = basicFloat(LLVMFAdd, "fadd", left, right);
					break;
				case cloth::OMinus:
					ir_result = basicFloat(LLVMFSub, "fsub", left, right);
					break;
				case cloth::OMul:
					ir_result = basicFloat(LLVMFMul, "fmul", left, right);
					break;
				case cloth::ODiv:
					ir_result = basicFloat(LLVMFDiv, "fdiv", left, right);
					break;
				case cloth::OMod:
					ir_result = LLVMBuildFRem(ir_builder, left, right, "");
					break;
				case cloth::OMulMul: {
					const LLVMValueRef fn_pow        = intrinsic(mod_module, "llvm.pow", &ty_compute, 1);
					LLVMValueRef       v_arguments[] = { left, right };
					ir_result                        = LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_pow), fn_pow, v_arguments, 2, "");
					break;
				}
				default:
					throw std::logic_error("Invalid primitive floating operation");
			}
			ir_result = roundFloat(ir_result);
			return operandType.width == 16 ? convertHalf(ir_result) : ir_result;
		}
		const bool b_unsigned = operandType.unsignedInteger();
		switch (op) {
			case cloth::OAmpersand:
				return LLVMBuildAnd(ir_builder, left, right, "");
			case cloth::OPipe:
				return LLVMBuildOr(ir_builder, left, right, "");
			case cloth::OCaret:
				return LLVMBuildXor(ir_builder, left, right, "");
			case cloth::OPlus:
				return LLVMBuildAdd(ir_builder, left, right, "");
			case cloth::OMinus:
				return LLVMBuildSub(ir_builder, left, right, "");
			case cloth::OMul:
				return LLVMBuildMul(ir_builder, left, right, "");
			case cloth::ODiv:
				guardDivisor(left, right, b_unsigned);
				return b_unsigned ? LLVMBuildUDiv(ir_builder, left, right, "") : LLVMBuildSDiv(ir_builder, left, right, "");
			case cloth::OMod:
				guardDivisor(left, right, b_unsigned);
				return b_unsigned ? LLVMBuildURem(ir_builder, left, right, "") : LLVMBuildSRem(ir_builder, left, right, "");
			case cloth::OMulMul:
				return integerPower(left, right, b_unsigned);
			default:
				throw std::logic_error("Invalid primitive integer operation");
		}
	}

	LLVMValueRef ScalarLowering::shift (cloth::Operator op, LLVMValueRef left, LLVMValueRef count, const cloth::ResolvedType &leftType,
	                                    bool unsignedCount) const {
		const LLVMTypeRef  target    = LLVMTypeOf(left);
		const unsigned     width     = LLVMGetIntTypeWidth(target);
		const LLVMTypeRef  limitType = LLVMIntTypeInContext(LLVMGetModuleContext(mod_module), std::bit_width(width));
		const LLVMValueRef checked   = checkedBelow(count, unsignedCount, integerConstant(limitType, width), declareShiftCountOutOfRange);
		const LLVMValueRef amount    = LLVMBuildIntCast2(ir_builder, checked, target, false, "");
		if (op == cloth::OShiftLeft) return LLVMBuildShl(ir_builder, left, amount, "");
		return leftType.unsignedInteger() ? LLVMBuildLShr(ir_builder, left, amount, "") : LLVMBuildAShr(ir_builder, left, amount, "");
	}
}
