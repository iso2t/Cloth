// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/class_objects.hpp>
#include <backend/dispatch.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/runtime.hpp>
#include <backend/string_value.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <cloth/abi.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/stmt/do_while_statement.hpp>
#include <ast/stmt/for_statement.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/stmt/while_statement.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace backend::detail {
	namespace {

		using Code         = cde::DiagnosticCode;
		namespace growable = growable_array;

		const cloth::Expression &resultSource (const cloth::Expression &producer, std::size_t slot) {
			const auto *list = dynamic_cast<const cloth::ResultListExpression *>(&producer);
			return list ? *list->values.at(slot) : producer;
		}

	}

	FunctionLowering::FunctionLowering (ModuleFunctions &functions, const LLVMBuilderRef builder, const FunctionBodyToEmit &body) :
	    mf_functions(functions),
	    ir_builder(builder),
	    di_function(functions.signature(*body.symbol, body.instance)),
	    rt_self(body.host ? *body.host : functions.receiverType(*body.symbol, body.instance)),
	    bf_body(functions.bodyFacts(body, rt_self)),
	    rv_returns(di_function.returns),
	    b_heapReturn(!body.defaultParameter && di_function.heapReturn),
	    sl_scalars(functions.module, builder, functions.program.layout),
	    bl_builtins(functions.module, builder, sl_scalars),
	    al_arrays(functions.module, builder) {
	}

	std::vector<LLVMValueRef> FunctionLowering::lowerValues (const cloth::Expression &expression, ResultView destinations) {
		const cloth::ExpressionInfo &info = bf_body.expressions.at(&expression);
		if (destinations.size() == 1 && info.resultKind() == cloth::ResultKind::Single)
			return { destinations.front().reference() ? storageAddress(expression) : lowerAs(expression, destinations.front()) };
		const LLVMValueRef        ir_result = lowerExpression(expression);
		std::vector<LLVMValueRef> v_results;
		if (!info.fallsThrough) return v_results;
		v_results.reserve(destinations.size());
		for (std::size_t st_index = 0; st_index < destinations.size(); ++st_index) {
			const std::size_t  st_source = info.types.size() == 1 ? 0 : st_index;
			const LLVMValueRef ir_slot   = selectResult(ir_builder, ir_result, info.types.size(), st_source);
			v_results.push_back(convertValue(ir_slot, info.types.at(st_source), destinations[st_index], resultSource(expression, st_source)));
		}
		return v_results;
	}

	void FunctionLowering::receive (const cloth::Statement &statement, const std::vector<cloth::ReceivingTarget> &targets, const cloth::Expression &producer,
	                                std::optional<bool> mutableBinding) {
		if (mutableBinding && dynamic_cast<const cloth::FunctionBlockExpression *>(&producer)) return;
		const cloth::ExpressionInfo &info     = bf_body.expressions.at(&producer);
		const LLVMValueRef           ir_value = lowerExpression(producer);
		if (!info.fallsThrough) return;
		// Capture all sources before the first write, including the source of a broadcast assignment.
		std::vector<LLVMValueRef> v_sources;
		v_sources.reserve(info.types.size());
		for (std::size_t st_index = 0; st_index < info.types.size(); ++st_index) {
			v_sources.push_back(snapshot(info.types[st_index], selectResult(ir_builder, ir_value, info.types.size(), st_index)));
		}
		for (std::size_t st_index = 0; st_index < targets.size(); ++st_index) {
			const auto *named = std::get_if<cloth::ReceivingTarget::Named>(&targets[st_index].value);
			if (!named) continue;
			const std::optional<LoweredValue> lv_target = mutableBinding ? std::nullopt : std::optional{ mutableTarget(statement, named->token) };
			const cloth::ResolvedType        &type      = lv_target ? lv_target->type : bf_body.localTypes.at(&named->token);
			if (!mf_functions.valueTypes.localType(type))
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported binding type",
				                           { { .span = named->token.getSpan(), .text = "unsupported result binding" } });
			const std::size_t  st_source = info.types.size() == 1 ? 0 : st_index;
			const LLVMValueRef ir_result = convertValue(v_sources[st_source], info.types[st_source], type, resultSource(producer, st_source));
			if (mutableBinding) {
				bindLocal(named->token, type, ir_result, *mutableBinding);
				continue;
			}
			storeValue(*lv_target, ir_result, &named->token);
		}
	}

	void FunctionLowering::lowerStatement (const cloth::Statement &statement) {
		const auto saved  = rc_write;
		const auto checks = bf_body.writeChecks.find(&statement);
		rc_write          = checks == bf_body.writeChecks.end() ? cloth::ReceiverChecks{} : checks->second;
		lowerStatementBody(statement);
		rc_write = saved;
	}

	void FunctionLowering::lowerStatementBody (const cloth::Statement &statement) {
		if (const auto selected = bf_body.writes.find(&statement); selected != bf_body.writes.end()) {
			const auto &[target, right] = cloth::updateOperands(statement);
			if (selected->second.indexed) {
				const auto &index = static_cast<const cloth::IndexExpression &>(*target);
				if (const auto *write = dynamic_cast<const cloth::ElementAssignmentStatement *>(&statement))
					lowerIndexed(index, *selected->second.indexed, selected->second, &write->op, right.get(), write->compound.get());
				else {
					const auto &field = static_cast<const cloth::FieldWriteStatement &>(statement);
					lowerIndexed(index, *selected->second.indexed, selected->second, &field.op, right.get(), field.compound.get());
				}
			} else {
				lowerSelectedUpdate(*target, memberReceiver(*target), right.get(), selected->second);
			}
			return;
		}
		if (const auto *group = dynamic_cast<const cloth::BindingGroupDeclaration *>(&statement))
			return receive(statement, group->targets, *group->initializer, group->isMutable);
		if (const auto *group = dynamic_cast<const cloth::MultiAssignmentStatement *>(&statement))
			return receive(statement, group->targets, *group->value, std::nullopt);
		if (const auto *bd_binding = dynamic_cast<const cloth::BindingDeclaration *>(&statement)) return lowerBinding(*bd_binding);
		if (const auto *as_write = dynamic_cast<const cloth::AssignmentStatement *>(&statement)) return lowerAssignment(*as_write);
		if (const auto *ea_write = dynamic_cast<const cloth::ElementAssignmentStatement *>(&statement); ea_write && !bf_body.writes.contains(ea_write))
			return lowerElementAssignment(*ea_write->target, ea_write->op.getOperator(), ea_write->value.get(), ea_write->compound.get());
		if (const auto *write = dynamic_cast<const cloth::IndirectWriteStatement *>(&statement)) {
			const auto slot = indirectSlot(*write->target);
			if (!slot) return;
			if (write->compound) return storeCompound(*slot, *write->compound);
			if (write->value) {
				checkOwner(slot->owner);
				return storeExpression(*slot, *write->value);
			}
			return lowerUpdate(*slot, *write->target, write->op.getOperator());
		}
		if (const auto *fw_write = dynamic_cast<const cloth::FieldWriteStatement *>(&statement)) return lowerFieldWrite(*fw_write);
		if (const auto *us_update = dynamic_cast<const cloth::UpdateStatement *>(&statement))
			return lowerUpdate(mutableTarget(*us_update, us_update->name), *us_update->target, us_update->op.getOperator(), &us_update->name);
		if (const auto *rs_return = dynamic_cast<const cloth::ReturnStatement *>(&statement)) return lowerReturn(rs_return->value.get());
		if (const auto *ws_loop = dynamic_cast<const cloth::WhileStatement *>(&statement)) return lowerWhile(*ws_loop);
		if (const auto *ds_loop = dynamic_cast<const cloth::DoWhileStatement *>(&statement)) return lowerDoWhile(*ds_loop);
		if (const auto *fs_loop = dynamic_cast<const cloth::ForStatement *>(&statement)) return lowerFor(*fs_loop);
		if (const auto *lj_jump = dynamic_cast<const cloth::LoopJumpStatement *>(&statement)) {
			const LoopBlocks &lb_blocks = m_loopBlocks.at(bf_body.jumpTargets.at(lj_jump));
			al_arrays.releaseSince(lb_blocks.owners);
			return branchOrUnreachable(lj_jump->isContinue() ? lb_blocks.continuation : lb_blocks.exit);
		}
		if (const auto *es_statement = dynamic_cast<const cloth::ExpressionStatement *>(&statement)) {
			lowerExpression(*es_statement->expression);
			return;
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering does not support this statement",
		                           { { .span = statement.getSpan(), .text = "unsupported statement" } });
	}

	const cloth::StateSelection &FunctionLowering::stateSelection (const cloth::Symbol &symbol, const cloth::ResolvedType &host) const {
		return mf_functions.program.dispatchTables.at(host).states.at(symbol.name.getNameKey());
	}

	void FunctionLowering::enterState (LLVMValueRef self, const cloth::StateSelection &state, const cloth::Expression *payload) {
		const LLVMContextRef    context = LLVMGetModuleContext(mf_functions.module);
		const LLVMTargetDataRef layout  = LLVMGetModuleDataLayout(mf_functions.module);
		const LLVMTypeRef       word    = LLVMIntPtrTypeInContext(context, layout);
		LLVMTypeRef             stored  = nullptr;
		LLVMValueRef            value   = nullptr;
		if (payload) {
			stored = mf_functions.valueTypes.localType(state.payload);
			if (!stored)
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "State payload has no native representation",
				                           { { .span = payload->getSpan(), .text = "unsupported state payload" } });
			value = lowerAs(*payload, state.payload);
			if (!value) return;
			value = snapshot(state.payload, value);
		}
		const LLVMValueRef address = objectCall(ir_builder, mf_functions.module, ObjectOperation::Enter,
		                                        { self, mf_functions.dispatch.stateTag(*state.selection),
		                                          LLVMConstInt(word, stored ? std::max<std::uint64_t>(1, LLVMABISizeOfType(layout, stored)) : 0, false),
		                                          LLVMConstInt(word, stored ? LLVMABIAlignmentOfType(layout, stored) : 1, false),
		                                          mf_functions.dispatch.payloadDisposer(mf_functions, state.payload) });
		if (stored) {
			if (mf_functions.valueTypes.ownsBuffers(state.payload))
				assignArray(address, state.payload, value);
			else
				LLVMBuildStore(ir_builder, value, address);
		}
		for (const auto &group : state.definition->members | std::views::values) {
			for (const cloth::Symbol &member : group) {
				if (member.kind != cloth::SymbolKind::StateInitializer) continue;
				const LLVMValueRef init = mf_functions.declareMember({ .symbol = &member, .owner = state.owner });
				LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(init), init, &self, 1, "");
			}
		}
	}

	void FunctionLowering::initializeClass (const cloth::ClassDeclaration &decl) {
		for (const cloth::ClassParentClause &parent : decl.parents) {
			const auto selected = bf_body.parentConstructors.find(&parent);
			if (selected == bf_body.parentConstructors.end()) continue;
			constexpr std::vector<cloth::CallArgument> empty;
			auto arguments = lowerArguments(parent.constructorArguments ? *parent.constructorArguments : empty, selected->second);
			if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return;
			invokeConstructor(selected->second, std::move(arguments), ir_self);
		}
		const ClassStorage &layout = mf_functions.objects.layout(rt_self);
		for (const auto *field : layout.fields) {
			const cloth::ResolvedType &fieldType = mf_functions.objects.fieldType(layout, *field);
			LLVMValueRef               value     = nullptr;
			if (const auto *parameter = std::get_if<const cloth::ClassParameterDeclaration *>(&field->declaration))
				value = readValue(*findLocal(&(*parameter)->parameter.name), fieldType);
			else
				value = lowerAs(*std::get<const cloth::ClassFieldDeclaration *>(field->declaration)->initializer, fieldType);
			if (!value) return;
			const LoweredValue destination = objectField(*field, { .handle = ir_self, .directSelf = true });
			if (growable::ownsBuffer(fieldType))
				assignArray(destination.operand, fieldType, value);
			else
				mf_functions.valueTypes.initializeSlot(ir_builder, fieldType, destination.operand, value, ir_self);
		}
		const auto &table = mf_functions.program.dispatchTables.at(rt_self);
		if (table.initialState) {
			const LLVMValueRef begin =
			    objectCall(ir_builder, mf_functions.module, ObjectOperation::BeginInitial, { ir_self, mf_functions.objects.typeTag(rt_self) });
			const auto activate = appendBlock("state.initial"), done = appendBlock("state.ready");
			LLVMBuildCondBr(ir_builder, sl_scalars.predicate(begin), activate, done);
			LLVMPositionBuilderAtEnd(ir_builder, activate);
			const auto        &selection = stateSelection(*table.initialState, rt_self);
			const LLVMValueRef initial   = mf_functions.declareMember({ .symbol = selection.selection, .owner = selection.owner });
			LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(initial), initial, &ir_self, 1, "");
			LLVMBuildBr(ir_builder, done);
			LLVMPositionBuilderAtEnd(ir_builder, done);
		}
		lowerReturn(nullptr);
	}

	void FunctionLowering::lowerLibraryIntrinsic (cloth::LibraryIntrinsic intrinsic, LLVMValueRef function) {
		using Operation                   = ObjectOperation;
		using Intrinsic                   = cloth::LibraryIntrinsic;
		const LLVMContextRef      context = LLVMGetModuleContext(mf_functions.module);
		std::vector<LLVMValueRef> operands(LLVMCountParams(function));
		LLVMGetParams(function, operands.data());
		if (intrinsic == Intrinsic::FormatScalar) {
			const auto result = bl_builtins.formatScalar(di_function.parameters[2], operands);
			al_arrays.releaseSince({});
			LLVMBuildRet(ir_builder, result);
			return;
		}
		if (auto *const result = bl_builtins.textIntrinsic(intrinsic, LLVMGetReturnType(LLVMGlobalGetValueType(function)), operands)) {
			al_arrays.releaseSince({});
			LLVMBuildRet(ir_builder, result);
			return;
		}
		if (const auto errorCases = cloth::fileErrorCases(intrinsic); !errorCases.empty()) {
			const bool        reading    = intrinsic == Intrinsic::FileRead;
			const LLVMTypeRef statusType = LLVMInt32TypeInContext(context);
			LLVMValueRef      bytes = nullptr, status = nullptr;
			LLVMTypeRef       descriptor = nullptr;
			if (reading) {
				descriptor = mf_functions.valueTypes.localType(di_function.returns.front().element());
				bytes      = storeInEntrySlot(LLVMConstNull(descriptor));
				status     = bl_builtins.call("cloth_rt_file_read", statusType, { ir_self, operands[1], bytes });
			} else if (intrinsic == Intrinsic::FileOpen || intrinsic == Intrinsic::FileOpenWrite) {
				const char *runtime = intrinsic == Intrinsic::FileOpen ? CLOTH_RT_SYMBOL(file_open) : CLOTH_RT_SYMBOL(file_open_write);
				status              = bl_builtins.call(runtime, statusType, { ir_self, storeInEntrySlot(operands[1]) });
			} else if (intrinsic == Intrinsic::FileWrite) {
				status = bl_builtins.call("cloth_rt_file_write", statusType, { ir_self, storeInEntrySlot(operands[1]) });
			} else if (intrinsic == Intrinsic::FileSeek) {
				status = bl_builtins.call("cloth_rt_file_seek", statusType, { ir_self, operands[1] });
			} else {
				const char *runtime = intrinsic == Intrinsic::FileClose ? "cloth_rt_file_close" : "cloth_rt_file_close_checked";
				status              = bl_builtins.call(runtime, statusType, { ir_self });
			}
			const auto                errorType = di_function.returns.back().element();
			const auto               &cases     = cloth::semantic::enumeration(errorType)->cases;
			const LLVMTypeRef         tag       = sl_scalars.type(errorType);
			std::vector<LLVMValueRef> tags{ LLVMConstNull(tag) };
			for (const auto name : errorCases) {
				const auto entry = std::ranges::find_if(cases, [&] (const auto &error) { return error.name.getNameKey() == name; });
				tags.push_back(LLVMConstInt(tag, static_cast<unsigned>(entry - cases.begin()), false));
			}
			const LLVMValueRef table     = LLVMConstArray2(tag, tags.data(), tags.size());
			LLVMValueRef       indices[] = { bl_builtins.number(32, 0), status };
			const LLVMValueRef address   = LLVMBuildGEP2(ir_builder, LLVMTypeOf(table), storeInEntrySlot(table), indices, 2, "");
			const LLVMValueRef        failed    = sl_scalars.boolean(LLVMBuildIsNotNull(ir_builder, status, ""));
			const LLVMValueRef        error     = nullable::pack(ir_builder, LLVMBuildLoad2(ir_builder, tag, address, ""), failed);
			std::vector<LLVMValueRef> results;
			if (reading) {
				const LLVMValueRef success = sl_scalars.boolean(LLVMBuildIsNull(ir_builder, status, ""));
				results.push_back(nullable::pack(ir_builder, LLVMBuildLoad2(ir_builder, descriptor, bytes, ""), success));
			}
			results.push_back(error);
			al_arrays.releaseSince({});
			LLVMBuildRet(ir_builder, packResults(ir_builder, results));
			return;
		}
		const auto returnOptional = [&] (const char *runtime) {
			const LLVMTypeRef  payload = mf_functions.valueTypes.localType(di_function.returns.front().element());
			const LLVMValueRef slot    = storeInEntrySlot(LLVMConstNull(payload));
			const LLVMValueRef present = bl_builtins.call(runtime, LLVMInt8TypeInContext(context), { slot, storeInEntrySlot(operands.front()) });
			const LLVMValueRef result  = nullable::pack(ir_builder, LLVMBuildLoad2(ir_builder, payload, slot, ""), present);
			al_arrays.releaseSince({});
			LLVMBuildRet(ir_builder, result);
		};
		switch (intrinsic) {
			case Intrinsic::SystemExit:
			case Intrinsic::SystemExitMessage: {
				operands[0] = sl_scalars.convert(operands[0], di_function.parameters[0], cloth::ResolvedType(cloth::KInteger));
				if (intrinsic == Intrinsic::SystemExitMessage) {
					const auto reason  = nullable::payload(ir_builder, operands[1]);
					const auto present = sl_scalars.predicate(nullable::presence(ir_builder, operands[1]));
					const auto text    = LLVMBuildSelect(ir_builder, present, reason, LLVMConstNull(LLVMTypeOf(reason)), "");
					const auto message = string_value::bytes(ir_builder, text);
					operands[1]        = message.data;
					operands.push_back(message.length);
				}
				const auto callee = intrinsic == Intrinsic::SystemExit ? declareExit(mf_functions.module) : declareExitMessage(mf_functions.module);
				LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(callee), callee, operands.data(), static_cast<unsigned>(operands.size()), "");
				LLVMBuildUnreachable(ir_builder);
				return;
			}
			case Intrinsic::DecodeUtf8:
				return returnOptional(CLOTH_RT_SYMBOL(decode_utf8));
			case Intrinsic::ConsoleReadLine:
				return returnOptional(CLOTH_RT_SYMBOL(text_input));
			case Intrinsic::PathReadDirectory:
				return returnOptional(CLOTH_RT_SYMBOL(path_read_directory));
			case Intrinsic::PathDirectoryStatus:
				LLVMBuildRet(ir_builder,
				             bl_builtins.call(CLOTH_RT_SYMBOL(path_directory_status), LLVMInt32TypeInContext(context), { storeInEntrySlot(operands.front()) }));
				return;
			case Intrinsic::ConsoleWrite:
				bl_builtins.call(CLOTH_RT_SYMBOL(text_write), LLVMVoidTypeInContext(context), { storeInEntrySlot(operands.front()), bl_builtins.number(8, 0) });
				break;
			case Intrinsic::ConsoleWriteError:
				bl_builtins.call(CLOTH_RT_SYMBOL(text_write_error), LLVMVoidTypeInContext(context), { storeInEntrySlot(operands.front()) });
				break;
			case Intrinsic::IntegerLeadingZeros:
			case Intrinsic::IntegerTrailingZeros:
				LLVMBuildRet(ir_builder, bl_builtins.integerZeros(ir_self, intrinsic == Intrinsic::IntegerLeadingZeros));
				return;
			case Intrinsic::IntegerToStringRadix:
				LLVMBuildRet(ir_builder, bl_builtins.integerText(rt_self, ir_self, LLVMGetParam(function, 1)));
				return;
			case Intrinsic::FloatAbs:
				LLVMBuildRet(ir_builder, bl_builtins.floatAbs(ir_self));
				return;
			case Intrinsic::FloatFormat:
				LLVMBuildRet(ir_builder, bl_builtins.floatText(rt_self, ir_self));
				return;
			case Intrinsic::MathSin:
				LLVMBuildRet(ir_builder, bl_builtins.callMath("sin", { operands[0] }));
				return;
			case Intrinsic::MathCos:
				LLVMBuildRet(ir_builder, bl_builtins.callMath("cos", { operands[0] }));
				return;
			case Intrinsic::MathTan:
				LLVMBuildRet(ir_builder, bl_builtins.callMath("tan", { operands[0] }));
				return;
			case Intrinsic::MathAtan2:
				LLVMBuildRet(ir_builder, bl_builtins.callMath("atan2", { operands[0], operands[1] }));
				return;
			case Intrinsic::NumericOrdered:
				LLVMBuildRet(ir_builder, objectCall(ir_builder, mf_functions.module, Operation::NumberOrdered, { operands[0], operands[1], operands[2] }));
				return;
			case Intrinsic::NumericError: {
				const auto message = string_value::bytes(ir_builder, LLVMGetParam(function, 0));
				bl_builtins.call("cloth_rt_error_bytes", LLVMVoidTypeInContext(context), { message.data, message.length });
				LLVMBuildUnreachable(ir_builder);
				return;
			}
			case Intrinsic::OwnershipAcquire:
				objectCall(ir_builder, mf_functions.module, Operation::Acquire, { ir_self, LLVMGetParam(function, 1) });
				break;
			case Intrinsic::OwnershipRelease:
				objectCall(ir_builder, mf_functions.module, Operation::Release, { ir_self, LLVMGetParam(function, 1) });
				break;
			case Intrinsic::OwnershipDelete:
				objectCall(ir_builder, mf_functions.module, Operation::Delete, { LLVMGetParam(function, 1), ir_self });
				break;
			case Intrinsic::OwnershipCheckMutation:
				objectCall(ir_builder, mf_functions.module, Operation::CheckMutation, { ir_self });
				break;
			case Intrinsic::OwnershipSetCleanup:
				objectCall(ir_builder, mf_functions.module, Operation::SetCleanup, { ir_self, LLVMGetParam(function, 1) });
				break;
			default:
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "This library intrinsic has no native implementation");
		}
		lowerReturn(nullptr);
	}

	void FunctionLowering::lowerFunction (const FunctionBodyToEmit &body) {
		if (body.enumInitializer) {
			rv_returns = { &di_function.requireValueType(), 1 };
			return lowerReturn(body.enumInitializer);
		}
		const LLVMValueRef function = body.function;
		const unsigned     offset   = hasObjectReceiver(*body.symbol, body.defaultParameter.has_value()) ? 1u : 0u;
		if (offset) {
			ir_self = LLVMGetParam(function, 0);
			if (mf_functions.program.structLayouts.contains(rt_self)) {
				lv_self.emplace(LoweredValue{ .operand = LLVMBuildExtractValue(ir_builder, ir_self, 0, ""),
				                              .type    = rt_self,
				                              .storage = ValueStorage::MutableSlot,
				                              .owner   = { .handle     = LLVMBuildExtractValue(ir_builder, ir_self, 1, ""),
				                                           .permission = LLVMBuildExtractValue(ir_builder, ir_self, 2, "") } });
			}
		}
		if (body.host) {
			const auto &symbol = *body.symbol;
			if (symbol.kind == cloth::SymbolKind::State || symbol.kind == cloth::SymbolKind::StateAttachment) {
				const cloth::StateSelectionDeclaration *declaration =
				    symbol.kind == cloth::SymbolKind::StateAttachment ?
				        std::get<const cloth::StateAttachmentDeclaration *>(symbol.declaration) :
				        dynamic_cast<const cloth::StateSelectionDeclaration *>(std::get<const cloth::StateBodyDeclaration *>(symbol.declaration));
				if (!declaration || !declaration->initial)
					throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Missing default state initializer",
					                           { { .span = symbol.name.getSpan(), .text = "default state selected here" } });
				enterState(ir_self, stateSelection(symbol, rt_self), declaration->initial->payload.get());
				if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) lowerReturn(nullptr);
				return;
			}
			const auto &selection = stateSelection(*mf_functions.program.declarations.at(&symbol).owner, rt_self);
			if (selection.payload != cloth::ResolvedType(cloth::KVoid)) {
				const LLVMTypeRef stored = mf_functions.valueTypes.localType(selection.payload);
				if (!stored)
					throw cde::ClothDiagnostic(Code::UnsupportedLowering, "State payload has no native representation",
					                           { { .span = selection.selection->name.getSpan(), .text = "unsupported state payload" } });
				const LLVMValueRef address =
				    objectCall(ir_builder, mf_functions.module, ObjectOperation::Payload, { ir_self, mf_functions.dispatch.stateTag(*selection.selection) });
				ir_statePayload = snapshot(selection.payload, LLVMBuildLoad2(ir_builder, stored, address, ""));
			}
			if (symbol.kind == cloth::SymbolKind::StateInitializer)
				return lowerBody(std::get<const cloth::StateInitializerDeclaration *>(symbol.declaration)->body);
		}
		// Native helpers read the incoming operands directly.
		if (di_function.intrinsic && !body.defaultParameter) return lowerLibraryIntrinsic(*di_function.intrinsic, function);
		const auto &signature = *std::get<const cloth::CallableSignature *>(body.symbol->declaration);
		if (const auto *implementation = signature.executableBody(); implementation && std::holds_alternative<cloth::CInteropBody>(implementation->value)) {
			if (!mf_functions.program.cInteropUnits.contains(di_function.file))
				throw cde::ClothDiagnostic(Code::InvalidCBinding, "This C binding must be called through its provider's public function",
				                           { { .span = body.symbol->name.getSpan(), .text = "C binding in another native module" } });
			// Keep a valid definition until Clang supplies the target ABI for this call.
			LLVMBuildUnreachable(ir_builder);
			return;
		}
		const auto       *primary  = dynamic_cast<const cloth::PrimaryConstructorDeclaration *>(&signature);
		const std::size_t st_count = body.defaultParameter.value_or(signature.parameters.size());
		if (body.heapArguments) ir_heapError = LLVMGetParam(function, static_cast<unsigned>(st_count + 1));
		for (std::size_t st_index = 0; st_index < st_count; ++st_index) {
			// Field initializers and parent arguments name the class header parameter. Defaults name the callable's parameter.
			const cloth::ParameterDeclaration &pd_parameter = primary && !body.defaultParameter ? primary->owner->parameters[st_index].parameter :
			                                                                                      signature.parameters[st_index];
			const auto                        &type         = di_function.parameters.at(st_index);
			const auto                         operand      = LLVMGetParam(function, static_cast<unsigned>(st_index) + offset);
			const bool                         writable     = !body.defaultParameter && pd_parameter.isMutable();
			if (body.heapArguments && !type.borrowDepth()) {
				// Defaults read the pending argument slots. The caller retains their cleanup until the actual call.
				const auto release = body.defaultParameter ? nullptr : LLVMGetParam(function, static_cast<unsigned>(st_count));
				bindHeapCell(pd_parameter.name, type, HeapCell::unpack(ir_builder, operand), writable, release,
				             !body.defaultParameter && di_function.requiredHeapParameters.contains(st_index));
			} else
				bindLocal(pd_parameter.name, type, operand, writable);
		}
		if (body.defaultParameter) {
			rv_returns = ResultView(di_function.parameters).subspan(st_count, 1);
			return lowerReturn(signature.parameters.at(st_count).defaultValue.get());
		}
		if (primary) return initializeClass(*primary->owner);
		if (const auto *secondary = dynamic_cast<const cloth::ConstructorDeclaration *>(&signature)) {
			const auto &delegation = secondary->delegation;
			const auto &selected   = bf_body.expressions.at(&delegation);
			auto        args       = lowerArguments(delegation.suppliedArguments, selected);
			if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return;
			invokeConstructor(selected, std::move(args), ir_self);
		}
		lowerBody(*signature.executableBody());
	}

	void FunctionLowering::lowerBody (const cloth::FunctionBody &body) {
		if (const cloth::ExpressionBody *eb_body = std::get_if<cloth::ExpressionBody>(&body.value)) {
			return lowerReturn(eb_body->expression.get());
		}
		if (const cloth::BlockBody *bb_body = std::get_if<cloth::BlockBody>(&body.value)) {
			lowerStatements(bb_body->statements);
			if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return;
			if (LLVMGetTypeKind(LLVMGetReturnType(LLVMGlobalGetValueType(LLVMGetBasicBlockParent(LLVMGetInsertBlock(ir_builder))))) == LLVMVoidTypeKind) {
				al_arrays.releaseSince({});
				LLVMBuildRetVoid(ir_builder);
				return;
			}
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering could not emit a return for this function body",
		                           { { .span = body.getSpan(), .text = "unsupported function body" } });
	}

}
