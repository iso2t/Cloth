// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include <ast/decl/declarations.hpp>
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
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace backend::detail {
	namespace {

		using Code         = cde::DiagnosticCode;
		namespace growable = growable_array;
		namespace rows     = rectangular_array;

		// A loop can revisit its condition, body, and step, including deferred reads emitted within them.
		class LoopRepetition {
		public:
			LoopRepetition (bool &active, bool canRepeat) : b_active(active), b_outer(active) {
				active |= canRepeat;
			}

			~LoopRepetition () {
				b_active = b_outer;
			}

			LoopRepetition (const LoopRepetition &)           = delete;
			LoopRepetition &operator=(const LoopRepetition &) = delete;

		private:
			bool      &b_active;
			const bool b_outer;
		};

		bool reachesLoopContinuation (const cloth::BodyFacts &facts, const cloth::LoopStatement &loop, const cloth::LoopBody &body) {
			const cloth::LoopTarget *target = loop.getLoopTarget().get();
			for (const cloth::StatementPtr &statement : body.statements) {
				const cloth::ControlFlow &flow = facts.controlFlow.at(statement.get());
				if (flow.continues.contains(target)) return true;
				if (!flow.fallsThrough) return false;
			}
			return true;
		}
	}

	LLVMValueRef FunctionLowering::lowerLogical (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
		const bool b_and = binary.op.getOperator() == cloth::OAnd;
		left             = lowerContextOperand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments);
		if (!left) return nullptr;
		const auto right = [&] { return lowerContextOperand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess); };
		// When the whole expression transfers control, there is no short-circuit path past the right operand.
		if (!info.fallsThrough) return right();
		LLVMBasicBlockRef       bb_left  = LLVMGetInsertBlock(ir_builder);
		LLVMBasicBlockRef       bb_right = appendBlock("logical.rhs");
		const LLVMBasicBlockRef bb_end   = appendBlock("logical.end");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(left), b_and ? bb_right : bb_end, b_and ? bb_end : bb_right);
		LLVMPositionBuilderAtEnd(ir_builder, bb_right);
		LLVMValueRef ir_right = right();
		if (!ir_right) {
			LLVMPositionBuilderAtEnd(ir_builder, bb_end);
			return left;
		}
		bb_right = LLVMGetInsertBlock(ir_builder);
		LLVMBuildBr(ir_builder, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		const LLVMValueRef ir_result = LLVMBuildPhi(ir_builder, LLVMTypeOf(left), "");
		LLVMAddIncoming(ir_result, &left, &bb_left, 1);
		LLVMAddIncoming(ir_result, &ir_right, &bb_right, 1);
		return ir_result;
	}

	LLVMValueRef FunctionLowering::lowerGuardedAccess (const cloth::GuardedAccessExpression &access, const cloth::ResolvedType *result) {
		const cloth::Expression     &e_receiver  = *access.getReceiver();
		const cloth::ExpressionInfo &ei_receiver = bf_body.expressions.at(&e_receiver);
		if (!ei_receiver.fallsThrough) return lowerExpression(e_receiver);
		const auto       &sourceType = ei_receiver.types.front();
		const auto        place      = bf_body.writableGuards.contains(access.payload.get())       ? writableAggregate(e_receiver) :
		                               bf_body.structReceiverGuards.contains(access.payload.get()) ? structPlace(e_receiver) :
		                                                                                             std::nullopt;
		LLVMValueRef      ir_payload = place ? readValue(*place, sourceType) : lowerExpression(e_receiver);
		const LLVMTypeRef ty_result  = result ? mf_functions.valueTypes.localType(*result) : nullptr;
		if (result && !ty_result)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported result type for guarded access",
			                           { { .span = access.getSpan(), .text = "unsupported guarded result" } });

		const LLVMBasicBlockRef bb_source = LLVMGetInsertBlock(ir_builder);
		LLVMBasicBlockRef       bb_end    = nullptr;
		if (ei_receiver.types.front().nullable()) {
			const LLVMBasicBlockRef bb_present = appendBlock("guard.present");
			bb_end                             = appendBlock("guard.end");
			LLVMBuildCondBr(ir_builder, sl_scalars.predicate(nullable::presence(ir_builder, ir_payload)), bb_present, bb_end);
			LLVMPositionBuilderAtEnd(ir_builder, bb_present);
			ir_payload = nullable::payload(ir_builder, ir_payload);
		}
		// A mutation needs the original slot, including its owner, shape witness and reloadable coordinates.
		if (place) m_guardedPlaces.emplace(access.payload.get(), *place);
		// The checked continuation reads this payload, including when it starts another guard.
		m_guardedPayloads.emplace(access.payload.get(), ir_payload);
		const LLVMValueRef ir_present = result ? lowerAs(*access.continuation, *result) : lowerExpression(*access.continuation);
		m_guardedPayloads.erase(access.payload.get());
		m_guardedPlaces.erase(access.payload.get());
		if (!bb_end) return ir_present;

		const LLVMBasicBlockRef bb_exit     = LLVMGetInsertBlock(ir_builder);
		const bool              b_continues = bf_body.expressions.at(access.continuation.get()).fallsThrough;
		if (b_continues) LLVMBuildBr(ir_builder, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		if (!ty_result) return nullptr;
		const LLVMValueRef ir_absent = LLVMConstNull(ty_result);
		if (!b_continues) return ir_absent;
		const LLVMValueRef ir_result  = LLVMBuildPhi(ir_builder, ty_result, "");
		LLVMValueRef       v_values[] = { ir_absent, ir_present };
		LLVMBasicBlockRef  v_blocks[] = { bb_source, bb_exit };
		LLVMAddIncoming(ir_result, v_values, v_blocks, 2);
		return ir_result;
	}

	LLVMValueRef FunctionLowering::lowerNullableFallback (const cloth::ElvisExpression &expression, const cloth::ResolvedType &result) {
		if (dynamic_cast<const cloth::NullLiteral *>(expression.left.get())) return lowerAs(*expression.fallback, result);
		const auto                &info    = bf_body.expressions.at(&expression);
		const cloth::ResolvedType &rt_left = contextOperandType(*expression.left, info.leftContext);
		const LLVMValueRef         ir_left = lowerContextOperand(*expression.left, info.leftContext, nullptr, info.receiverChecks.beforeArguments);
		if (!rt_left.nullable()) return convertValue(ir_left, rt_left, result, *expression.left);
		const LLVMValueRef      ir_present = result.nullable() ? ir_left : nullable::payload(ir_builder, ir_left);
		const LLVMBasicBlockRef bb_left    = LLVMGetInsertBlock(ir_builder);
		const LLVMBasicBlockRef bb_missing = appendBlock("nullable.fallback");
		const LLVMBasicBlockRef bb_end     = appendBlock("nullable.end");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(nullable::presence(ir_builder, ir_left)), bb_end, bb_missing);
		LLVMPositionBuilderAtEnd(ir_builder, bb_missing);
		LLVMValueRef      ir_fallback = lowerContextAs(*expression.fallback, info.rightContext, info.receiverChecks.atAccess, result);
		LLVMBasicBlockRef bb_exit     = LLVMGetInsertBlock(ir_builder);
		if (ir_fallback) LLVMBuildBr(ir_builder, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		if (!ir_fallback) return ir_present;
		const LLVMValueRef ir_result  = LLVMBuildPhi(ir_builder, LLVMTypeOf(ir_present), "");
		LLVMValueRef       v_values[] = { ir_present, ir_fallback };
		LLVMBasicBlockRef  v_blocks[] = { bb_left, bb_exit };
		LLVMAddIncoming(ir_result, v_values, v_blocks, 2);
		return ir_result;
	}

	ResultExit FunctionLowering::makeResultExit (ResultView types, LLVMBasicBlockRef block) {
		ResultExit exit{ .types = types, .block = block, .phi = nullptr, .buffers = {}, .scope = {} };
		if (!types.empty()) {
			const LLVMTypeRef ty_result = mf_functions.resultType(types);
			if (!ty_result) throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires representable result types");
			exit.buffers.reserve(types.size());
			for (const cloth::ResolvedType &type : types) {
				exit.buffers.push_back(mf_functions.valueTypes.ownsBuffers(type) ? allocateArrayOwner(type, ArrayLifetimes::Kind::Temporary) : nullptr);
			}
			const LLVMBasicBlockRef bb_site = LLVMGetInsertBlock(ir_builder);
			LLVMPositionBuilderAtEnd(ir_builder, block);
			exit.phi = LLVMBuildPhi(ir_builder, ty_result, "");
			LLVMPositionBuilderAtEnd(ir_builder, bb_site);
		}
		exit.scope = al_arrays.mark();
		return exit;
	}

	void FunctionLowering::yieldResults (const ResultExit &exit, std::span<LLVMValueRef> values) const {
		for (std::size_t st_index = 0; st_index < values.size(); ++st_index) {
			if (const LLVMValueRef ir_owner = exit.buffers[st_index]) {
				assignArray(ir_owner, exit.types[st_index], values[st_index]);
				values[st_index] = LLVMBuildLoad2(ir_builder, LLVMTypeOf(values[st_index]), ir_owner, "");
			}
		}
		LLVMValueRef ir_result = packResults(ir_builder, values);
		al_arrays.releaseSince(exit.scope);
		LLVMBasicBlockRef bb_from = LLVMGetInsertBlock(ir_builder);
		LLVMBuildBr(ir_builder, exit.block);
		if (exit.phi) LLVMAddIncoming(exit.phi, &ir_result, &bb_from, 1);
	}

	LLVMValueRef FunctionLowering::lowerDeferred (const cloth::DeferredBinding &binding, const cloth::ResolvedType *view) {
		const cloth::FunctionBlockExpression &block    = *binding.block;
		const ResultView                      types    = bf_body.expressions.at(&block).types;
		ResultExit                            exit     = makeResultExit(types, appendBlock("deferred.end"));
		ResultExit *const                     re_outer = re_deferred;
		re_deferred                                    = &exit;
		lowerStatements(std::get<cloth::BlockBody>(block.declaration.body.value).statements);
		re_deferred = re_outer;
		if (types.empty() && !LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) LLVMBuildBr(ir_builder, exit.block);
		LLVMPositionBuilderAtEnd(ir_builder, exit.block);
		if (types.empty()) return nullptr;
		const LLVMValueRef         ir_result = selectResult(ir_builder, exit.phi, types.size(), binding.resultIndex);
		const cloth::ResolvedType &type      = types[binding.resultIndex];
		return type.nullable() && view && !view->nullable() ? nullable::payload(ir_builder, ir_result) : ir_result;
	}

	void FunctionLowering::lowerReturn (const cloth::Expression *expression) {
		const ResultView types = re_deferred ? re_deferred->types : rv_returns;
		if (!re_deferred && b_heapReturn && expression) {
			if (const auto *conditional = dynamic_cast<const cloth::IfExpression *>(expression)) {
				lowerIf(*conditional, false, {}, true);
				return;
			}
			if (bf_body.expressions.at(expression).suppliesHeapCell(*expression)) {
				const auto cell = lowerHeapCell(*expression, types.front());
				if (!cell.address) return;
				al_arrays.releaseSince({});
				LLVMBuildRet(ir_builder, cell.pack(ir_builder));
				return;
			}
		}
		std::vector<LLVMValueRef> v_results;
		if (expression) {
			v_results = lowerValues(*expression, types);
			if (!bf_body.expressions.at(expression).fallsThrough) return;
		}
		if (re_deferred) return yieldResults(*re_deferred, v_results);
		for (std::size_t st_index = 0; st_index < types.size(); ++st_index) {
			if (!mf_functions.valueTypes.ownsBuffers(types[st_index])) continue;
			// Detach an independent buffer before releasing the callee's owners.
			const LLVMTypeRef  ty_value = LLVMTypeOf(v_results[st_index]);
			const LLVMValueRef ir_owner = allocateEntrySlot(ir_builder, ty_value, LLVMConstNull(ty_value));
			assignArray(ir_owner, types[st_index], v_results[st_index]);
			v_results[st_index] = LLVMBuildLoad2(ir_builder, ty_value, ir_owner, "");
		}
		al_arrays.releaseSince({});
		if (const LLVMValueRef ir_result = packResults(ir_builder, v_results))
			LLVMBuildRet(ir_builder, ir_result);
		else
			LLVMBuildRetVoid(ir_builder);
	}

	LLVMValueRef FunctionLowering::lowerIf (const cloth::IfExpression &conditional, bool fallsThrough, ResultView types, bool returnTail) {
		const LLVMBasicBlockRef bb_end = fallsThrough ? appendBlock("if.end") : nullptr;
		if (!types.empty() && !mf_functions.resultType(types))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires representable conditional results",
			                           { { .span = conditional.getSpan(), .text = "unsupported conditional result" } });
		ResultExit exit     = makeResultExit(types, bb_end);
		const auto lowerArm = [&] (const std::vector<cloth::StatementPtr> &statements) {
			lowerStatements(statements, types.empty() ? nullptr : &exit, returnTail);
			if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) branchOrUnreachable(bb_end);
		};
		for (const cloth::ConditionalBranch &cb_branch : conditional.branches) {
			const ArrayLifetimes::Mark condition    = al_arrays.mark();
			const LLVMValueRef         ir_condition = lowerExpression(*cb_branch.condition);
			al_arrays.endStatement(condition);
			if (!ir_condition) break;
			const LLVMBasicBlockRef bb_then = appendBlock("if.then");
			const LLVMBasicBlockRef bb_else = appendBlock("if.else");
			LLVMBuildCondBr(ir_builder, sl_scalars.predicate(ir_condition), bb_then, bb_else);
			LLVMPositionBuilderAtEnd(ir_builder, bb_then);
			lowerArm(cb_branch.statements);
			LLVMPositionBuilderAtEnd(ir_builder, bb_else);
		}
		if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) {
			if (conditional.otherwise)
				lowerArm(conditional.otherwise->statements);
			else
				branchOrUnreachable(bb_end);
		}
		if (bb_end) LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		return exit.phi;
	}

	LLVMBasicBlockRef FunctionLowering::appendBlock (const char *name) const {
		const LLVMContextRef ctx_context = LLVMGetModuleContext(mf_functions.module);
		const LLVMValueRef   fn_function = LLVMGetBasicBlockParent(LLVMGetInsertBlock(ir_builder));
		return LLVMAppendBasicBlockInContext(ctx_context, fn_function, name);
	}

	LLVMBasicBlockRef FunctionLowering::branchToNewBlock (const char *name) const {
		const LLVMBasicBlockRef bb_next = appendBlock(name);
		LLVMBuildBr(ir_builder, bb_next);
		LLVMPositionBuilderAtEnd(ir_builder, bb_next);
		return bb_next;
	}

	LLVMBasicBlockRef FunctionLowering::loopExit (const cloth::LoopStatement &loop) const {
		return bf_body.controlFlow.at(&loop).fallsThrough ? appendBlock("loop.end") : nullptr;
	}

	void FunctionLowering::branchOnLoopCondition (LLVMValueRef predicate, LLVMBasicBlockRef body, LLVMBasicBlockRef exit) const {
		if (exit)
			LLVMBuildCondBr(ir_builder, predicate, body, exit);
		else
			LLVMBuildBr(ir_builder, body);
	}

	void FunctionLowering::branchOrUnreachable (const LLVMBasicBlockRef target) const {
		// A statically dead arm can contain a jump whose destination the checker ruled out.
		if (target)
			LLVMBuildBr(ir_builder, target);
		else
			LLVMBuildUnreachable(ir_builder);
	}

	void FunctionLowering::lowerLoopBody (const cloth::LoopStatement &loop, const cloth::LoopBody &body, LoopBlocks blocks) {
		const cloth::LoopTarget *lt_target = loop.getLoopTarget().get();
		blocks.owners                      = al_arrays.mark();
		m_loopBlocks.emplace(lt_target, blocks);
		lowerStatements(body.statements);
		m_loopBlocks.erase(lt_target);
		if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) branchOrUnreachable(blocks.continuation);
	}

	void FunctionLowering::lowerWhile (const cloth::WhileStatement &loop) {
		const LoopRepetition       repetition(b_siteMayRepeat, reachesLoopContinuation(bf_body, loop, loop.body));
		const LLVMBasicBlockRef    bb_test      = branchToNewBlock("while.cond");
		const ArrayLifetimes::Mark condition    = al_arrays.mark();
		const LLVMValueRef         ir_condition = lowerExpression(*loop.condition);
		al_arrays.endStatement(condition);
		if (!ir_condition) return;

		const LLVMBasicBlockRef bb_body = appendBlock("while.body");
		const LoopBlocks        lb_blocks{ .continuation = bb_test, .exit = loopExit(loop) };
		branchOnLoopCondition(sl_scalars.predicate(ir_condition), bb_body, lb_blocks.exit);
		LLVMPositionBuilderAtEnd(ir_builder, bb_body);
		lowerLoopBody(loop, loop.body, lb_blocks);
		if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
	}

	LLVMBasicBlockRef FunctionLowering::loopContinuation (const cloth::LoopStatement &loop, const cloth::LoopBody &body, const char *name) const {
		return reachesLoopContinuation(bf_body, loop, body) ? appendBlock(name) : nullptr;
	}

	void FunctionLowering::lowerDoWhile (const cloth::DoWhileStatement &loop) {
		const LLVMBasicBlockRef bb_body = branchToNewBlock("do.body");
		const LoopBlocks        lb_blocks{ .continuation = loopContinuation(loop, loop.body, "do.cond"), .exit = loopExit(loop) };
		const LoopRepetition    repetition(b_siteMayRepeat, lb_blocks.continuation != nullptr);
		lowerLoopBody(loop, loop.body, lb_blocks);
		if (lb_blocks.continuation) {
			LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.continuation);
			const ArrayLifetimes::Mark condition    = al_arrays.mark();
			const LLVMValueRef         ir_condition = lowerExpression(*loop.condition);
			al_arrays.endStatement(condition);
			if (ir_condition) branchOnLoopCondition(sl_scalars.predicate(ir_condition), bb_body, lb_blocks.exit);
		}
		if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
	}

	void FunctionLowering::lowerFor (const cloth::ForStatement &loop) {
		const cloth::Expression     &e_source  = loop.source.getExpression();
		const cloth::ExpressionInfo &ei_source = bf_body.expressions.at(&e_source);
		if (!ei_source.fallsThrough) {
			// An exit from the source precedes the binding and any jumps belonging to this loop.
			lowerExpression(e_source);
			return;
		}
		const cloth::Iteration &it_loop = bf_body.iterations.at(&loop);
		if (it_loop.kind == cloth::IterationKind::Range) {
			if ((!it_loop.element.integer() && !it_loop.element.floating()) || bf_body.localTypes.at(&loop.binding.name) != it_loop.element ||
			    !mf_functions.valueTypes.localType(ei_source.types.front()))
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM range iteration requires a numeric range with a matching counter type",
				                           { { .span = loop.source.getSpan(), .text = "unsupported range loop" } });
			return lowerRangeLoop(loop, lowerRange(e_source, it_loop.element), it_loop.element);
		}
		const auto &types      = mf_functions.program.structLayouts;
		const auto  fieldIndex = [&] (const cloth::ResolvedType &owner, const cloth::Symbol *symbol) {
			const auto &fields = types.at(owner).fields;
			return static_cast<unsigned>(std::ranges::find(fields, symbol, &cloth::StructLayout::Field::symbol) - fields.begin());
		};
		const cloth::ResolvedType &container  = it_loop.snapshot ? it_loop.snapshot->types.front() : ei_source.types.front();
		const unsigned             slots      = it_loop.snapshot ? fieldIndex(container, it_loop.slots) : 0;
		const cloth::ResolvedType &rt_source  = it_loop.snapshot ? types.at(container).fields.at(slots).type : container;
		const bool                 b_growable = growable::ownsBuffer(rt_source);
		const LLVMTypeRef          ty_source  = !loop.stepper ? mf_functions.valueTypes.localType(rt_source) : nullptr;
		if (!ty_source || (!b_growable && LLVMGetTypeKind(ty_source) != LLVMArrayTypeKind))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM iteration requires an array with supported element storage",
			                           { { .span = loop.source.getSpan(), .text = "unsupported iteration source" } });
		if (!b_growable && !LLVMGetArrayLength2(ty_source)) {
			lowerExpression(e_source);
			return;
		}
		const cloth::ResolvedType &rt_binding = bf_body.localTypes.at(&loop.binding.name);
		if (!mf_functions.valueTypes.localType(rt_binding))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported storage type for this loop binding",
			                           { { .span = loop.binding.getSpan(), .text = "unsupported loop binding type" } });

		// Capture the input before the body can modify it. A read-only local already holds an independent buffer.
		ArrayBuffer ab_source{};
		if (it_loop.snapshot) {
			const LLVMValueRef value = lowerUnaryOperator(e_source, *it_loop.snapshot);
			if (!value) return;
			const auto cells  = growable::elements(ir_builder, LLVMBuildExtractValue(ir_builder, value, slots, ""));
			ab_source.address = cells.data;
			ab_source.length  = cells.length;
		} else {
			ab_source = lowerArrayBuffer(e_source, AddressUse::ReadOnly);
		}
		LLVMBasicBlockRef       bb_start = LLVMGetInsertBlock(ir_builder);
		const LLVMBasicBlockRef bb_body  = appendBlock("for.body");
		LoopBlocks              lb_blocks{ .continuation = loopContinuation(loop, loop.body, "for.next"), .exit = loopExit(loop) };
		const LoopRepetition    repetition(b_siteMayRepeat, lb_blocks.continuation != nullptr && (b_growable || LLVMGetArrayLength2(ty_source) > 1));
		if (b_growable)
			branchOnLoopCondition(LLVMBuildIsNotNull(ir_builder, ab_source.length, ""), bb_body, lb_blocks.exit);
		else
			LLVMBuildBr(ir_builder, bb_body);
		LLVMPositionBuilderAtEnd(ir_builder, bb_body);
		const LLVMTypeRef  ty_index = LLVMTypeOf(ab_source.length);
		const LLVMValueRef ir_index = LLVMBuildPhi(ir_builder, ty_index, "");
		LLVMValueRef       ir_zero  = LLVMConstNull(ty_index);
		LLVMAddIncoming(ir_index, &ir_zero, &bb_start, 1);
		const auto         storedElement = rows::supported(rt_source) ? rows::openType(rt_source.element()) : rt_source.element();
		const LLVMTypeRef  ty_array      = b_growable ? LLVMArrayType2(mf_functions.valueTypes.slotType(storedElement), 0) : ty_source;
		const LLVMValueRef cell          = arrayElementAddress(ty_array, ab_source.address, ir_index);
		LLVMValueRef       ir_element    = b_growable ? mf_functions.valueTypes.loadLocal(ir_builder, storedElement, cell) :
		                                                LLVMBuildLoad2(ir_builder, LLVMGetElementType(ty_array), cell, "");
		if (it_loop.snapshot) ir_element = LLVMBuildExtractValue(ir_builder, ir_element, fieldIndex(rt_source.element(), it_loop.slotValue), "");
		bindLocal(loop.binding.name, rt_binding, convertValue(ir_element, rows::supported(rt_source) ? storedElement : it_loop.element, rt_binding, e_source),
		          true);
		lowerLoopBody(loop, loop.body, lb_blocks);
		if (lb_blocks.continuation) {
			LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.continuation);
			LLVMValueRef ir_next = LLVMBuildAdd(ir_builder, ir_index, LLVMConstInt(ty_index, 1, false), "");
			LLVMAddIncoming(ir_index, &ir_next, &lb_blocks.continuation, 1);
			const LLVMValueRef ir_more = LLVMBuildICmp(ir_builder, LLVMIntULT, ir_next, ab_source.length, "");
			branchOnLoopCondition(ir_more, bb_body, lb_blocks.exit);
		}
		if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
	}

	RangeValue FunctionLowering::lowerRange (const cloth::Expression &expression, const cloth::ResolvedType &type, LLVMValueRef evaluated) {
		if (!evaluated) {
			const cloth::ExpressionInfo &ei_range = bf_body.expressions.at(&expression);
			// An inline range supplies the endpoints directly, including for integers wider than a machine word.
			if (const auto *be_range = dynamic_cast<const cloth::BinaryExpression *>(&expression);
			    be_range && ei_range.range == cloth::RangeOperation::Construct && isBuiltinOperation(ei_range))
				return lowerRangeBounds(*be_range, type);
			evaluated = lowerExpression(expression);
		}
		// Public endpoints can change after construction.
		return RangeValue::unpackChecked(ir_builder, evaluated, sl_scalars, type);
	}

	RangeValue FunctionLowering::lowerRangeBounds (const cloth::BinaryExpression &range, const cloth::ResolvedType &type) {
		const auto  &info     = bf_body.expressions.at(&range);
		LLVMValueRef ir_start = lowerContextAs(*range.left, info.leftContext, info.receiverChecks.beforeArguments, type);
		LLVMValueRef ir_end   = lowerContextAs(*range.right, info.rightContext, info.receiverChecks.atAccess, type);
		if (type.floating()) {
			ir_start = sl_scalars.roundFloat(ir_start);
			ir_end   = sl_scalars.roundFloat(ir_end);
			sl_scalars.checkFiniteRangeBounds(ir_start, ir_end, type.width);
		}
		const LLVMTypeRef ty_flag = LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module));
		return { .start = ir_start, .end = ir_end, .inclusive = LLVMConstInt(ty_flag, range.op.getOperator() == cloth::ORangeInclusive, false) };
	}

	void FunctionLowering::lowerRangeLoop (const cloth::ForStatement &loop, RangeValue range, const cloth::ResolvedType &type) {
		const cloth::Operator          o_step    = loop.stepper ? loop.stepper->op.getOperator() : cloth::OPlusPlus;
		const cloth::BinaryExpression *be_update = loop.stepper ? loop.stepper->compound.get() : nullptr;
		const cloth::Operator          operation = be_update ? be_update->op.getOperator() : o_step;
		const bool                     bitwise   = type.integer() && (cloth::isBitwiseMask(operation) || cloth::isShift(operation));
		const auto                    *update    = be_update ? &bf_body.expressions.at(be_update) : nullptr;
		const bool                     computed  = update && (bitwise || !isBuiltinOperation(*update));
		if (loop.stepper) {
			bool b_supported = o_step == cloth::OAssign || o_step == cloth::OPlusPlus || o_step == cloth::OMinusMinus;
			if (update) b_supported = !update->fallsThrough || (update->resultKind() == cloth::ResultKind::Single && update->types.front() == type);
			if (!b_supported || bf_body.references.at(&loop.stepper->target) != &loop.binding.name)
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM range steps require an update of the loop counter with its own type",
				                           { { .span = loop.stepper->span, .text = "unsupported range step" } });
		}

		LLVMValueRef ir_lower = range.start, ir_upper = range.end;
		if (loop.stepper) {
			// An explicit step can traverse bounds written in either order. The written end controls exclusion.
			const LLVMValueRef ir_ascending = sl_scalars.compare(cloth::OLessEqual, range.start, range.end, type);
			ir_lower                        = LLVMBuildSelect(ir_builder, ir_ascending, range.start, range.end, "");
			ir_upper                        = LLVMBuildSelect(ir_builder, ir_ascending, range.end, range.start, "");
		}
		const LLVMValueRef ir_nonempty = sl_scalars.withinRangeEnd(ir_lower, ir_upper, range.inclusive, type);
		if (LLVMIsNull(ir_nonempty)) return;

		LLVMBasicBlockRef       bb_entry = LLVMGetInsertBlock(ir_builder);
		const LLVMBasicBlockRef bb_body  = appendBlock("range.body");
		LoopBlocks const        lb_blocks{ .continuation = loopContinuation(loop, loop.body, "range.next"), .exit = loopExit(loop) };
		const LoopRepetition    repetition(b_siteMayRepeat, lb_blocks.continuation != nullptr);
		branchOnLoopCondition(ir_nonempty, bb_body, lb_blocks.exit);
		LLVMPositionBuilderAtEnd(ir_builder, bb_body);
		const LLVMValueRef ir_counter = LLVMBuildPhi(ir_builder, LLVMTypeOf(range.start), "");
		LLVMAddIncoming(ir_counter, &range.start, &bb_entry, 1);
		const LoweredValue &lv_counter = bindLocal(loop.binding.name, type, ir_counter, true);
		lowerLoopBody(loop, loop.body, lb_blocks);
		if (lb_blocks.continuation) {
			LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.continuation);
			// Capture the counter left by the body before the right operand can change it.
			const LLVMValueRef         ir_current = readValue(lv_counter, type);
			const cloth::Expression   *e_value    = loop.stepper ? loop.stepper->value.get() : nullptr;
			const ArrayLifetimes::Mark step       = al_arrays.mark();
			// Bitwise and overloaded operations supply the next value. Built-in arithmetic still checks overflow on the projected amount.
			const auto   stepOp    = computed ? cloth::OAssign : operation;
			LLVMValueRef ir_amount = nullptr;
			if (computed)
				ir_amount = lowerBinary(*be_update, ir_current);
			else if (update)
				ir_amount = lowerContextAs(*e_value, update->rightContext, update->receiverChecks.atAccess, type);
			else if (e_value)
				ir_amount = lowerAs(*e_value, type);
			al_arrays.endStatement(step);
			if (!e_value || ir_amount) {
				auto [ir_next, ir_fits]         = sl_scalars.rangeStep(stepOp, ir_current, ir_amount, type);
				const LLVMValueRef ir_lowerTest = sl_scalars.compare(cloth::OLessEqual, ir_lower, ir_next, type);
				const LLVMValueRef ir_upperTest = loop.stepper ? sl_scalars.compare(cloth::OLessEqual, ir_next, ir_upper, type) :
				                                                 sl_scalars.withinRangeEnd(ir_next, ir_upper, range.inclusive, type);
				LLVMValueRef       ir_inRange   = LLVMBuildAnd(ir_builder, ir_lowerTest, ir_upperTest, "");
				if (loop.stepper) {
					const LLVMValueRef ir_notEnd = sl_scalars.compare(cloth::ONotEqual, ir_next, range.end, type);
					ir_inRange                   = LLVMBuildAnd(ir_builder, ir_inRange, LLVMBuildOr(ir_builder, range.inclusive, ir_notEnd, ""), "");
				}
				const LLVMValueRef ir_repeat = LLVMBuildAnd(ir_builder, ir_fits, ir_inRange, "");
				if (e_value || type.floating()) {
					// A nonzero float step can round back to the saved counter, even for an implicit increment.
					const bool         integerDelta = type.integer() && (stepOp == cloth::OPlus || stepOp == cloth::OMinus);
					const LLVMValueRef ir_unchanged = integerDelta ? LLVMBuildIsNull(ir_builder, ir_amount, "") :
					                                                 sl_scalars.compare(cloth::OEqual, ir_current, ir_next, type);
					sl_scalars.guardRangeProgress(ir_unchanged, ir_repeat);
				}
				LLVMBasicBlockRef bb_backedge = LLVMGetInsertBlock(ir_builder);
				LLVMAddIncoming(ir_counter, &ir_next, &bb_backedge, 1);
				branchOnLoopCondition(ir_repeat, bb_body, lb_blocks.exit);
			}
		}
		if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
	}

	void FunctionLowering::lowerStatements (const std::vector<cloth::StatementPtr> &statements, const ResultExit *tail, bool returnTail) {
		const ArrayLifetimes::Mark scope = al_arrays.mark();
		for (const cloth::StatementPtr &sp_statement : statements) {
			const bool                 b_fallsThrough = bf_body.controlFlow.at(sp_statement.get()).fallsThrough;
			const ArrayLifetimes::Mark statement      = al_arrays.mark();
			if ((returnTail || tail) && b_fallsThrough && &sp_statement == &statements.back()) {
				// The checker requires a trailing expression in each continuing value arm.
				const auto &es_tail = static_cast<const cloth::ExpressionStatement &>(*sp_statement);
				if (returnTail)
					lowerReturn(es_tail.expression.get());
				else {
					std::vector<LLVMValueRef> v_results = lowerValues(*es_tail.expression, tail->types);
					yieldResults(*tail, v_results);
				}
			} else {
				lowerStatement(*sp_statement);
			}
			al_arrays.endStatement(statement);
			if (!b_fallsThrough) break;
		}
		al_arrays.endScope(scope);
	}
}
