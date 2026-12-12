// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/dispatch.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/runtime.hpp>
#include <backend/string_value.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <cloth/abi.h>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <diagnostics.hpp>
#include <file/source_file.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace backend::detail {
	namespace {

		using Code = cde::DiagnosticCode;

		void reportExit (LLVMBuilderRef builder, LLVMModuleRef module, LLVMValueRef status, const cloth::TokenSpan &site) {
			if (LLVMIsAConstantInt(status) && LLVMIsNull(status)) return;
			// Embed the source excerpt so the runtime can render it for its own terminal.
			const auto path  = site.source ? cloth::pathUtf8(site.source->getPath()) : "";
			const auto line  = site.source ? site.source->getLine(site.startLine) : std::string_view{};
			const auto bytes = string_value::bytes(builder, string_value::constant(module, line));
			const auto word  = LLVMTypeOf(bytes.length);
			const auto code  = LLVMBuildGlobalStringPtr(builder, cde::toString(Code::NonzeroExit).c_str(), "cloth.exit.code");
			const auto file  = LLVMBuildGlobalStringPtr(builder, path.c_str(), "cloth.exit.file");
			callRuntime(builder, module, CLOTH_RT_SYMBOL(report_exit_at), LLVMVoidTypeInContext(LLVMGetModuleContext(module)),
			            { status, code, file, bytes.data, bytes.length, LLVMConstInt(word, site.startLine, false), LLVMConstInt(word, site.startCol - 1, false),
			              LLVMConstInt(word, site.endCol - 1, false) });
		}
	}

	LLVMValueRef FunctionLowering::packStructReceiver (LLVMValueRef address, const ObjectAccess &owner) const {
		const LLVMContextRef context  = LLVMGetModuleContext(mf_functions.module);
		const LLVMValueRef   fields[] = { address, owner.handle ? owner.handle : LLVMConstNull(LLVMInt64TypeInContext(context)),
		                                  owner.permission ? owner.permission : LLVMConstInt(LLVMInt8TypeInContext(context), owner.directSelf, false) };
		return packResults(ir_builder, fields);
	}

	LLVMValueRef FunctionLowering::memberReceiver (const cloth::Expression &source, LLVMValueRef evaluated) {
		const auto &info = bf_body.expressions.at(&source);
		if (info.types.empty() || !mf_functions.program.structLayouts.contains(info.types.front())) {
			const LLVMValueRef value = evaluated ? evaluated : lowerExpression(source);
			if (value && !info.types.empty() && info.types.front() == cloth::ResolvedType(cloth::KString)) return snapshot(info.types.front(), value);
			return value;
		}
		if (!evaluated) {
			if (const auto place = structPlace(source)) return packStructReceiver(place->operand, place->owner);
			evaluated = lowerExpression(source);
		}
		return evaluated ? packStructReceiver(localSlot(info.types.front(), evaluated), {}) : nullptr;
	}

	bool FunctionLowering::valueReceiver (const cloth::ResolvedType &type) const {
		return type.primitiveFamily() || type.enumeration() || mf_functions.program.structLayouts.contains(type);
	}

	void FunctionLowering::checkMemberReceiver (LLVMValueRef self, const cloth::ResolvedType &type, bool directSelf, bool check) const {
		if (mf_functions.program.structLayouts.contains(type)) {
			checkOwner({ .handle = LLVMBuildExtractValue(ir_builder, self, 1, ""), .permission = LLVMBuildExtractValue(ir_builder, self, 2, "") });
		} else if (check && type.objectReference()) {
			objectData({ .handle = self, .directSelf = directSelf });
		}
	}

	void FunctionLowering::invokeConstructor (const cloth::ExpressionInfo &info, std::vector<LLVMValueRef> arguments, LLVMValueRef self) const {
		arguments.insert(arguments.begin(), self);
		const LLVMValueRef constructor = mf_functions.declareFunction(*info.symbol, info.instance);
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(constructor), constructor, arguments.data(), static_cast<unsigned>(arguments.size()), "");
	}

	LLVMValueRef FunctionLowering::lowerConstruction (const cloth::ClassCreationExpression &creation, const cloth::ExpressionInfo &info) {
		std::vector<LLVMValueRef> arguments = lowerArguments(creation.suppliedArguments, info);
		if (!info.fallsThrough) return nullptr;
		if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return afterTerminatingDefault(info.types);
		const cloth::ResolvedType &type = info.types.front();
		const LLVMValueRef         self = mf_functions.objects.create(ir_builder, type, mf_functions);
		invokeConstructor(info, std::move(arguments), self);
		return self;
	}

	LLVMValueRef FunctionLowering::lowerObjectCall (const cloth::CallSite &call, const cloth::ExpressionInfo &info, const cloth::Expression *receiver) {
		const bool numberState  = info.dispatch && info.dispatch->kind == cloth::DispatchKind::State && mf_functions.program.isNumber(info.dispatch->receiver);
		const LLVMValueRef self = numberState && receiver ? lowerAs(*receiver, info.dispatch->receiver) : receiver ? memberReceiver(*receiver) : ir_self;
		if (!self) return nullptr;
		const auto &type = receiver ? bf_body.expressions.at(receiver).types.front() : rt_self;
		if (!type.objectReference() && !valueReceiver(type))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Native member calls require a supported receiver type",
			                           { { .span = call.getSpan(), .text = "unsupported method dispatch" } });
		const bool directSelf = !receiver || bf_body.isDirectReceiver(*receiver);
		if (info.receiverChecks.beforeArguments) checkMemberReceiver(self, type, directSelf, true);
		std::vector<LLVMValueRef> arguments = lowerArguments(call.suppliedArguments, info, self);
		if (!info.fallsThrough) return nullptr;
		if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return afterTerminatingDefault(info.types);
		if (info.dispatch && info.dispatch->kind != cloth::DispatchKind::Direct) {
			const auto        &contract      = *info.argumentContract;
			const auto        &typeArguments = mf_functions.arguments(info.contractInstance);
			const LLVMValueRef boxedMethod   = numberState ? mf_functions.declareMember(info.dispatch->contract, typeArguments) : nullptr;
			const LLVMValueRef function      = mf_functions.dispatch.method(ir_builder, *info.dispatch, typeArguments, self, directSelf, boxedMethod);
			arguments.insert(arguments.begin(), self);
			const LLVMTypeRef  signature = mf_functions.functionType(contract, info.contractInstance);
			const LLVMValueRef result    = LLVMBuildCall2(ir_builder, signature, function, arguments.data(), static_cast<unsigned>(arguments.size()), "");
			return adoptResults(result, mf_functions.signature(contract, info.contractInstance).returns);
		}
		checkMemberReceiver(self, type, directSelf, info.receiverChecks.atAccess);
		return callMember(*info.symbol, info.instance, self, std::move(arguments));
	}

	LLVMValueRef FunctionLowering::callMember (const cloth::Symbol &symbol, const cloth::GenericInstance *instance, LLVMValueRef self,
	                                           std::vector<LLVMValueRef> arguments) {
		arguments.insert(arguments.begin(), self);
		const LLVMValueRef function = mf_functions.declareFunction(symbol, instance);
		const LLVMValueRef result =
		    LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(function), function, arguments.data(), static_cast<unsigned>(arguments.size()), "");
		return adoptResults(result, mf_functions.signature(symbol, instance).returns);
	}

	LLVMValueRef FunctionLowering::lowerFormatCall (const cloth::CallExpression &call, const cloth::ExpressionInfo &info) {
		const auto               &args = info.boundArguments(call.suppliedArguments);
		const auto               &pack = *info.formatCall;
		const cloth::ResolvedType text(cloth::KString);
		LLVMValueRef              pattern = nullptr;
		std::vector<LLVMValueRef> values;
		for (size_t i = 0; i < args.size(); ++i) {
			const auto &operand = *args[i].expression;
			if (!bf_body.expressions.at(&operand).fallsThrough) return lowerExpression(operand);
			if (i == pack.patternIndex)
				pattern = lowerArgument(operand, text);
			else
				values.push_back(lowerArgument(operand, pack.instances.at(values.size())->signature.parameters[2]));
		}
		auto strings = text;
		strings.suffixes.emplace_back(cloth::ArraySuffix{});
		const auto   word        = sl_scalars.type(cloth::ResolvedType(cloth::KUsize));
		LLVMValueRef parseArgs[] = { pattern, LLVMConstInt(word, values.size(), false) };
		const auto   parts       = bl_builtins.textIntrinsic(cloth::LibraryIntrinsic::FormatParts, mf_functions.valueTypes.localType(strings), parseArgs);
		adoptResults(parts, { &strings, 1 });
		const auto data     = growable_array::elements(ir_builder, parts).data;
		const auto textType = string_value::type(mf_functions.module);
		const auto part     = [&] (size_t index) {
			auto offset = LLVMConstInt(word, index, false);
			return LLVMBuildLoad2(ir_builder, textType, LLVMBuildGEP2(ir_builder, textType, data, &offset, 1, ""), "");
		};
		std::vector<LLVMValueRef> rendered{ part(0) };
		for (size_t i = 0; i < values.size(); ++i) {
			const auto   fn         = mf_functions.declareFunction(*pack.renderer, pack.instances[i]);
			LLVMValueRef operands[] = { part(2 * i + 1), LLVMConstInt(word, i + 1, false), values[i] };
			rendered.push_back(adoptText(LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn), fn, operands, 3, "")));
			rendered.push_back(part(2 * i + 2));
		}
		return rendered.size() == 1 ? snapshot(text, rendered.front()) : adoptText(bl_builtins.join(rendered));
	}

	LLVMValueRef FunctionLowering::lowerCall (const cloth::CallExpression &call, bool takeHeapResult) {
		const cloth::ExpressionInfo &ei_call = bf_body.expressions.at(&call);
		if (ei_call.formatCall) return lowerFormatCall(call, ei_call);
		if (ei_call.consumedOwner && ei_call.types.empty()) {
			LLVMValueRef       slot    = m_locals.at(ei_call.consumedOwner).heapOwnerSlot;
			const LLVMValueRef release = declareHeapRelease(mf_functions.module);
			LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(release), release, &slot, 1, "");
			return nullptr;
		}
		if (ei_call.callsLocal) {
			const LoweredValue &local      = m_locals.at(bf_body.references.at(&call.name));
			const auto          type       = local.type.nullable() ? local.type.element() : local.type;
			const auto          parameters = type.functionParameters(), results = type.functionResults();
			// Capture the current target before an argument can reassign this local.
			const LLVMValueRef        target = readValue(local, type);
			std::vector<LLVMValueRef> arguments;
			arguments.reserve(parameters.size());
			for (std::size_t i = 0; i < parameters.size(); ++i) {
				const LLVMValueRef arg = lowerArgument(*call.suppliedArguments[i].expression, parameters[i]);
				if (!arg) return nullptr;
				arguments.push_back(arg);
			}
			const LLVMTypeRef  signature = mf_functions.functionType(parameters, results, call.name.getSpan());
			const LLVMValueRef result    = LLVMBuildCall2(ir_builder, signature, target, arguments.data(), static_cast<unsigned>(arguments.size()), "");
			return adoptResults(result, results);
		}
		const cloth::Symbol *sym_callee = ei_call.symbol;
		if (sym_callee && sym_callee->kind == cloth::SymbolKind::Method) return lowerObjectCall(call, ei_call, nullptr);
		if (!sym_callee || sym_callee->kind != cloth::SymbolKind::Function || ei_call.dispatch) {
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a direct call to a free function",
			                           { { .span = call.getSpan(), .text = "unsupported call" } });
		}
		// Validate the callee's ABI before its arguments when evaluation can reach the call.
		bool heapArguments = false, reachesCall = true;
		for (const auto &arg : ei_call.boundArguments(call.suppliedArguments)) {
			const auto &info = bf_body.expressions.at(arg.expression.get());
			heapArguments |= info.suppliesHeapCell(*arg.expression);
			reachesCall &= info.fallsThrough;
		}
		const LLVMValueRef fn_callee =
		    reachesCall && !hasTerminatingDefault(ei_call) ? mf_functions.declareFunction(*sym_callee, ei_call.instance, heapArguments) : nullptr;
		std::vector<LLVMValueRef> v_arguments = lowerArguments(call.suppliedArguments, ei_call, nullptr, heapArguments);
		if (!reachesCall) return nullptr;
		const auto &signature = mf_functions.signature(*sym_callee, ei_call.instance);
		if (!fn_callee) return afterTerminatingDefault(signature.returns, takeHeapResult);
		if (cloth::exitsProcess(signature.intrinsic)) {
			const auto status = sl_scalars.convert(v_arguments[0], signature.parameters[0], cloth::ResolvedType(cloth::KInteger));
			reportExit(ir_builder, mf_functions.module, status, call.name.getSpan());
		}
		const LLVMValueRef ir_result =
		    LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_callee), fn_callee, v_arguments.data(), static_cast<unsigned>(v_arguments.size()), "");
		if (!ei_call.fallsThrough) {
			LLVMBuildUnreachable(ir_builder);
			return nullptr;
		}
		if (!signature.heapReturn) return adoptResults(ir_result, signature.returns);
		if (takeHeapResult) return ir_result;
		// A value use keeps even an aggregate payload alive through the enclosing statement.
		const auto cell = HeapCell::unpack(ir_builder, ir_result);
		const auto slot = al_arrays.own(LLVMTypeOf(cell.handle), ArrayLifetimes::Kind::Temporary, false, declareHeapRelease(mf_functions.module));
		LLVMBuildStore(ir_builder, cell.handle, slot);
		const auto &type = signature.returns.front();
		return readValue({ .operand = cell.address, .type = type, .storage = ValueStorage::ReadOnlySlot }, type);
	}

	bool FunctionLowering::hasTerminatingDefault (const cloth::ExpressionInfo &info) const {
		if (info.omittedParameters.empty()) return false;
		const auto &contract          = *std::get<const cloth::CallableSignature *>((info.argumentContract ? info.argumentContract : info.symbol)->declaration);
		const cloth::BodyFacts &facts = mf_functions.facts(info.contractInstance);
		return std::ranges::any_of(info.omittedParameters,
		                           [&] (std::size_t index) { return !facts.defaultEffects.at(&contract.parameters.at(index)).fallsThrough; });
	}

	LLVMValueRef FunctionLowering::afterTerminatingDefault (ResultView results, bool heapResult) const {
		// The default exits before the call. Its nominal continuation still needs the native result type, including an address for a reference.
		LLVMPositionBuilderAtEnd(ir_builder, appendBlock("default.unreachable"));
		if (results.empty()) return nullptr;
		const LLVMTypeRef ty_result = heapResult ? HeapCell::type(LLVMGetModuleContext(mf_functions.module)) : mf_functions.resultType(results);
		if (!ty_result) throw cde::ClothDiagnostic(Code::UnsupportedFunctionAbi, "LLVM lowering requires representable call results");
		return LLVMGetUndef(ty_result);
	}

	LLVMValueRef FunctionLowering::lowerArgument (const cloth::Expression &argument, const cloth::ResolvedType &type, bool heapArguments) {
		if (type.reference()) return storageAddress(argument);
		if (bf_body.expressions.at(&argument).fallsThrough && !mf_functions.valueTypes.localType(type))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported argument type",
			                           { { .span = argument.getSpan(), .text = "unsupported argument type" } });
		const LLVMValueRef value = lowerAs(argument, type);
		if (!value) return nullptr;
		if (heapArguments && !type.borrowDepth()) return HeapCell{ .address = localSlot(type, value) }.pack(ir_builder);
		return snapshot(type, value);
	}

	std::vector<LLVMValueRef> FunctionLowering::lowerArguments (const std::vector<cloth::CallArgument> &written, const cloth::ExpressionInfo &info,
	                                                            LLVMValueRef self, bool heapArguments) {
		const auto                   &supplied  = info.boundArguments(written);
		const cloth::Symbol          &contract  = *(info.argumentContract ? info.argumentContract : info.symbol);
		const cloth::DeclarationInfo &signature = mf_functions.signature(contract, info.contractInstance);
		std::vector<LLVMValueRef>     v_arguments(signature.parameters.size());
		std::vector<LLVMValueRef>     pending;
		const auto                    release = heapArguments ? declareHeapRelease(mf_functions.module) : nullptr;
		const auto                    report  = heapArguments ? declareRuntimeError(mf_functions.module) : nullptr;
		// Evaluate in source order, then pass each value in its checked parameter position.
		for (std::size_t st_index = 0; st_index < supplied.size(); ++st_index) {
			const std::size_t          st_parameter = info.parameterForArgument.at(st_index);
			const cloth::ResolvedType &type         = signature.parameters.at(st_parameter);
			const cloth::Expression   &argument     = *supplied[st_index].expression;
			if (heapArguments && bf_body.expressions.at(&argument).suppliesHeapCell(argument)) {
				const auto cell = lowerHeapCell(argument, type);
				if (!cell.address) return v_arguments;
				// A later written argument can return, break, or continue before the callee owns this cell.
				const auto slot = al_arrays.own(LLVMTypeOf(cell.handle), ArrayLifetimes::Kind::Temporary, false, release);
				LLVMBuildStore(ir_builder, cell.handle, slot);
				pending.push_back(slot);
				v_arguments.at(st_parameter) = cell.pack(ir_builder);
				continue;
			}
			const LLVMValueRef ir_argument = lowerArgument(argument, type, heapArguments);
			if (!ir_argument) return v_arguments;
			v_arguments.at(st_parameter) = ir_argument;
		}
		const auto &cs_contract = *std::get<const cloth::CallableSignature *>(contract.declaration);
		for (const std::size_t st_index : info.omittedParameters) {
			const bool                heapPrefix = heapArguments && st_index != 0;
			const LLVMValueRef        fn_default = mf_functions.declareDefault(contract, st_index, info.contractInstance, heapPrefix);
			std::vector<LLVMValueRef> prefix(v_arguments.begin(), v_arguments.begin() + static_cast<std::ptrdiff_t>(st_index));
			if (heapPrefix) prefix.insert(prefix.end(), { release, report });
			if (hasObjectReceiver(contract, true)) prefix.insert(prefix.begin(), self);
			const LLVMValueRef ir_default =
			    LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_default), fn_default, prefix.data(), static_cast<unsigned>(prefix.size()), "");
			if (!mf_functions.facts(info.contractInstance).defaultEffects.at(&cs_contract.parameters.at(st_index)).fallsThrough) {
				LLVMBuildUnreachable(ir_builder);
				return v_arguments;
			}
			const auto  value        = adoptResults(ir_default, ResultView(signature.parameters).subspan(st_index, 1));
			const auto &type         = signature.parameters[st_index];
			v_arguments.at(st_index) = heapArguments && !type.borrowDepth() ? HeapCell{ .address = localSlot(type, value) }.pack(ir_builder) : value;
		}
		if (heapArguments) {
			const auto context = LLVMGetModuleContext(mf_functions.module);
			const auto zero    = LLVMConstNull(LLVMInt64TypeInContext(context));
			v_arguments.insert(v_arguments.end(), { release, report });
			for (const auto slot : pending) LLVMBuildStore(ir_builder, zero, slot);
		}
		return v_arguments;
	}
}
