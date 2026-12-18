// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/class_objects.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/runtime.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <cloth/object.h>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/resolved_type.hpp>
#include <token/token.hpp>

namespace backend::detail {
	namespace {

		using Code         = cde::DiagnosticCode;
		namespace growable = growable_array;
		namespace rows     = rectangular_array;

		RangeValue constraintRange (const cloth::BindingConstraint &constraint, LLVMTypeRef type) {
			return { .start     = scalarConstant(type, constraint.lower),
			         .end       = scalarConstant(type, constraint.upper),
			         .inclusive = LLVMConstInt(LLVMInt1TypeInContext(LLVMGetTypeContext(type)), constraint.upperInclusive, false) };
		}
	}

	LLVMValueRef FunctionLowering::bindingBounds (const cloth::Token &name, const cloth::ResolvedType &type) const {
		const auto constraint = bf_body.bindingConstraints.find(&name);
		if (constraint == bf_body.bindingConstraints.end()) return nullptr;
		const LLVMTypeRef endpoint = mf_functions.valueTypes.localType(type);
		const LLVMValueRef range  = constraintRange(constraint->second, endpoint).pack(ir_builder, RangeValue::constraintType(endpoint));
		const LLVMValueRef bounds = LLVMAddGlobal(mf_functions.module, LLVMTypeOf(range), "cloth.binding.range");
		LLVMSetInitializer(bounds, range);
		LLVMSetLinkage(bounds, LLVMPrivateLinkage);
		LLVMSetGlobalConstant(bounds, true);
		LLVMSetUnnamedAddress(bounds, LLVMGlobalUnnamedAddr);
		return bounds;
	}

	const LoweredValue &FunctionLowering::bindLocal (const cloth::Token &name, const cloth::ResolvedType &type, LLVMValueRef value, bool isMutable) {
		if (type.reference()) return bindReference(name, value, isMutable);
		ValueStorage vs_storage = ValueStorage::MutableSlot;
		if (!isMutable) {
			const bool needsSlot = bf_body.referencedLocals.contains(&name) || cloth::semantic::hasArrayShape(type) ||
			                       mf_functions.valueTypes.ownsBuffers(type);
			vs_storage           = needsSlot ? ValueStorage::ReadOnlySlot : ValueStorage::Direct;
		}
		LLVMValueRef bounds = nullptr;
		if (isMutable && mf_functions.borrows.constraintField && bf_body.referencedLocals.contains(&name)) bounds = bindingBounds(name, type);
		if (vs_storage != ValueStorage::Direct) value = localSlot(type, value, ArrayLifetimes::Kind::Local);
		// A deferred block can bind the same declaration at several read sites.
		m_locals.erase(&name);
		return m_locals.emplace(&name, LoweredValue{ .operand = value, .type = type, .storage = vs_storage, .constraint = bounds }).first->second;
	}

	void FunctionLowering::bindHeapCell (const cloth::Token &name, const cloth::ResolvedType &type, const HeapCell &cell, bool writable, LLVMValueRef release,
	                                     bool mayConsume) {
		LLVMValueRef cleanup = nullptr;
		if (release) {
			cleanup = al_arrays.own(LLVMTypeOf(cell.handle), ArrayLifetimes::Kind::Local, false, release);
			LLVMBuildStore(ir_builder, cell.handle, cleanup);
		}
		// A parameter that never moves or frees its cell stays live for every borrow inside this invocation.
		const ObjectAccess owner{ .handle     = mayConsume ? cell.handle : LLVMConstNull(LLVMTypeOf(cell.handle)),
		                          .permission = LLVMConstInt(LLVMInt8TypeInContext(LLVMGetModuleContext(mf_functions.module)), ClothBorrowHeapCell, false) };
		m_locals.erase(&name);
		m_locals.emplace(&name, LoweredValue{ .operand       = cell.address,
		                                      .type          = type,
		                                      .storage       = writable ? ValueStorage::MutableSlot : ValueStorage::ReadOnlySlot,
		                                      .owner         = owner,
		                                      .constraint    = type.integer() || type.floating() ? cell.bounds : nullptr,
		                                      .heapOwnerSlot = cleanup });
	}

	HeapCell FunctionLowering::lowerHeapCell (const cloth::Expression &initializer, const cloth::ResolvedType &type, const cloth::Token *binding) {
		const auto &info = bf_body.expressions.at(&initializer);
		if (info.fallsThrough && !mf_functions.valueTypes.slotType(type))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported heap payload type",
			                           { { .span = initializer.getSpan(), .text = "unsupported heap payload" } });
		if (const auto *source = info.consumedOwner) {
			const LoweredValue &prior = m_locals.at(source);
			LLVMBuildStore(ir_builder, LLVMConstNull(LLVMTypeOf(prior.owner.handle)), prior.heapOwnerSlot);
			return { .address = prior.operand, .handle = prior.owner.handle, .bounds = prior.constraint };
		}
		if (const auto *call = dynamic_cast<const cloth::CallExpression *>(&initializer)) {
			const auto record = lowerCall(*call, true);
			return record ? HeapCell::unpack(ir_builder, record) : HeapCell{};
		}
		const auto        &allocation = static_cast<const cloth::HeapAllocationExpression &>(initializer);
		const LLVMValueRef value      = lowerAs(*allocation.initializer, type);
		if (!value) return {};
		if (binding) guardBindingConstraint(*binding, value);
		auto                   &types   = mf_functions.valueTypes;
		const LLVMModuleRef     module  = mf_functions.module;
		const LLVMContextRef    context = LLVMGetModuleContext(module);
		const LLVMTargetDataRef layout  = LLVMGetModuleDataLayout(module);
		const LLVMTypeRef       word    = LLVMIntPtrTypeInContext(context, layout);
		const LLVMTypeRef       stored  = types.slotType(type);
		const LLVMValueRef      dispose = types.ownsBuffers(type) ? types.bufferDisposer(type, StoragePlace::Slot) :
		                                                            LLVMConstNull(LLVMPointerTypeInContext(context, 0));
		const LLVMValueRef      handle  = callRuntime(ir_builder, module, "cloth_rt_heap_create", LLVMInt64TypeInContext(context),
		                                              { LLVMConstInt(word, LLVMABISizeOfType(layout, stored), false),
		                                                LLVMConstInt(word, LLVMABIAlignmentOfType(layout, stored), false), dispose });
		const LLVMValueRef      address = objectData({ .handle = handle });
		if (growable::ownsBuffer(type))
			assignArray(address, type, value);
		else
			types.initializeSlot(ir_builder, type, address, value, handle);
		return { .address = address, .handle = handle, .bounds = binding ? bindingBounds(*binding, type) : nullptr };
	}

	void FunctionLowering::lowerBinding (const cloth::BindingDeclaration &binding) {
		if (bf_body.deferredBindings.contains(&binding.name)) return;
		if (!bf_body.controlFlow.at(&binding).fallsThrough) {
			// An inferred local has no type when the initializer leaves before producing a value.
			lowerExpression(*binding.initializer);
			return;
		}
		const auto it_type = bf_body.localTypes.find(&binding.name);
		if (it_type == bf_body.localTypes.end() || !mf_functions.valueTypes.localType(it_type->second)) {
			throw cde::ClothDiagnostic(
			    Code::UnsupportedLowering, "LLVM lowering requires a supported storage type for this local",
			    { { .span = binding.type ? binding.type->getSpan() : binding.initializer->getSpan(), .text = "unsupported local type" } });
		}
		if (bf_body.heapOwners.contains(&binding.name)) {
			const auto cell = lowerHeapCell(*binding.initializer, it_type->second, &binding.name);
			if (cell.address) bindHeapCell(binding.name, it_type->second, cell, binding.isMutable, declareHeapRelease(mf_functions.module), true);
			return;
		}
		if (binding.type && binding.type->isReference()) {
			if (const LLVMValueRef address = storageAddress(*binding.initializer)) bindReference(binding.name, address, binding.isMutable);
			return;
		}
		if (const LLVMValueRef ir_value = lowerAs(*binding.initializer, it_type->second)) {
			guardBindingConstraint(binding.name, ir_value);
			bindLocal(binding.name, it_type->second, ir_value, binding.isMutable);
		}
	}

	void FunctionLowering::guardBindingConstraint (const cloth::Token &write, LLVMValueRef value) {
		const auto it_check = bf_body.constraintChecks.find(&write);
		if (it_check == bf_body.constraintChecks.end()) return;
		const cloth::BindingConstraint &constraint = bf_body.bindingConstraints.at(it_check->second);
		const cloth::ResolvedType      &type       = bf_body.localTypes.at(it_check->second);
		guardConstraintRange(constraintRange(constraint, LLVMTypeOf(value)), value, type);
	}

	void FunctionLowering::guardConstraintRange (const RangeValue &range, LLVMValueRef value, const cloth::ResolvedType &type) {
		bl_builtins.guard(LLVMBuildNot(ir_builder, rangeContains(range, value, type), ""), "binding constraint violated", ir_heapError);
	}

	LoweredValue FunctionLowering::mutableTarget (const cloth::Statement &write, const cloth::Token &name) const {
		const auto          it_target = bf_body.references.find(&name);
		const LoweredValue *lv_target = it_target == bf_body.references.end() ? nullptr : findLocal(it_target->second);
		if (!lv_target && ir_self && it_target != bf_body.references.end() && !bf_body.writes.contains(&write)) {
			if (const auto *field = mf_functions.field(it_target->second)) return selfField(*field);
		}
		if (!lv_target || lv_target->storage != ValueStorage::MutableSlot || bf_body.writes.contains(&write)) {
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a built-in update on a mutable local",
			                           { { .span = name.getSpan(), .text = "unsupported assignment target" } });
		}
		return *lv_target;
	}

	void FunctionLowering::lowerAssignment (const cloth::AssignmentStatement &assignment) {
		// The checker records a compound assignment's read and arithmetic on its synthetic binary expression.
		storeExpression(mutableTarget(assignment, assignment.name), *assignment.value, &assignment.name);
	}

	void FunctionLowering::lowerElementAssignment (const cloth::IndexExpression &target, cloth::Operator op, const cloth::Expression *value,
	                                               const cloth::BinaryExpression *compound) {
		const cloth::ExpressionInfo &ei_array = bf_body.expressions.at(target.array.get());
		if (!ei_array.fallsThrough) {
			lowerExpression(*target.array);
			return;
		}
		const cloth::ResolvedType &rt_array = ei_array.types.front();
		if (lowerRectangularWrite(target, op, value, compound)) return;
		if (growable::supported(rt_array)) {
			const auto lv_array = writableAggregate(*target.array);
			if (!lv_array || lv_array->storage != ValueStorage::MutableSlot)
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a writable growable array local",
				                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
			return lowerGrowableElementAssignment(*lv_array, target, op, value, compound);
		}
		const ArrayAccess write{ .use = AddressUse::Write };
		auto              buffer = rt_array.array() ? tryArrayAddress(*target.array, write) : std::nullopt;
		if (!buffer)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a mutable fixed-size array for this assignment",
			                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
		auto cell = fixedElementAddress(std::move(*buffer), mf_functions.valueTypes.slotType(rt_array), target, write);
		if (!cell) return;
		const cloth::ResolvedType rt_element = rt_array.element();
		const LoweredValue        lv_element{ .operand = cell->operand,
		                                      .type    = rt_element,
		                                      .storage = ValueStorage::MutableSlot,
		                                      .place   = arrayElementPlace(rt_element),
		                                      .owner   = cell->owner,
		                                      .reload  = std::move(cell->reload) };
		if (compound) return storeCompound(lv_element, *compound);
		if (value) return storeExpression(lv_element, *value);
		lowerUpdate(lv_element, target, op);
	}

	LLVMValueRef FunctionLowering::rowAddress (const LoweredValue &root, std::span<const LLVMValueRef> offsets) {
		checkOwner(root.owner);
		auto         type  = rows::openType(root.type.nullable() ? root.type.element() : root.type);
		auto        &types = mf_functions.valueTypes;
		LLVMValueRef slot  = root.address().operand;
		if (root.type.nullable()) slot = nullable::payloadAddress(ir_builder, types.localType(type), slot);
		for (LLVMValueRef offset : offsets) {
			if (type.nullable()) {
				type = type.element();
				slot = nullable::payloadAddress(ir_builder, types.localType(type), slot);
			}
			const auto cells = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot, ""));
			sl_scalars.checkedArrayIndex(offset, true, cells.length);
			type = type.element();
			slot = LLVMBuildGEP2(ir_builder, types.slotType(type), cells.data, &offset, 1, "");
		}
		return slot;
	}

	LLVMValueRef FunctionLowering::rowOffsets (const LoweredValue &root, const std::vector<const cloth::IndexExpression *> &path,
	                                           std::vector<LLVMValueRef> &offsets) {
		auto         type  = rows::openType(root.type.nullable() ? root.type.element() : root.type);
		auto        &types = mf_functions.valueTypes;
		LLVMValueRef slot  = nullptr;
		for (const auto *index : std::views::reverse(path)) {
			const LLVMValueRef raw = lowerExpression(*index->index);
			if (!raw) return nullptr;
			if (!slot || arrayReadSlot(*index->index) == AddressUse::ReadOnly) slot = rowAddress(root, offsets);
			if (type.nullable()) {
				type = type.element();
				slot = nullable::payloadAddress(ir_builder, types.localType(type), slot);
			}
			const auto   cells     = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot, ""));
			const auto  &indexType = bf_body.expressions.at(index->index.get()).types.front();
			LLVMValueRef offset    = sl_scalars.checkedArrayIndex(raw, indexType.unsignedInteger(), cells.length);
			offsets.push_back(offset);
			type = type.element();
			slot = LLVMBuildGEP2(ir_builder, types.slotType(type), cells.data, &offset, 1, "");
		}
		return slot;
	}

	bool FunctionLowering::lowerRectangularWrite (const cloth::IndexExpression &target, cloth::Operator op, const cloth::Expression *value,
	                                              const cloth::BinaryExpression *compound) {
		std::vector<const cloth::IndexExpression *> path;
		const auto                                 &base = indexRoot(target, path);
		if (path.empty()) return false;
		const auto &baseType = bf_body.expressions.at(&base).types.front();
		if (!rows::supported(baseType)) return false;
		const auto root = writableAggregate(base);
		if (!root || root->storage != ValueStorage::MutableSlot)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a writable rectangular array",
			                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
		std::vector<LLVMValueRef> offsets;
		const LLVMValueRef        cell = rowOffsets(*root, path, offsets);
		if (!cell) return true;
		const auto type = rows::openType(bf_body.expressions.at(target.array.get()).types.front().element());
		// The RHS may replace the whole array. Retain coordinates and resolve them again before writing.
		LLVMValueRef result = nullptr;
		if (compound) {
			const LLVMValueRef old =
			    readValue({ .operand = cell, .type = type, .storage = ValueStorage::ReadOnlySlot }, bf_body.expressions.at(compound->left.get()).types.front());
			result = lowerBinary(*compound, old);
			if (result) result = convertValue(result, bf_body.expressions.at(compound).types.front(), type, *compound);
		} else if (value) {
			result = lowerAs(*value, type);
		} else {
			lowerUpdate({ .operand = cell, .type = type, .storage = ValueStorage::MutableSlot }, target, op);
			return true;
		}
		if (!result) return true;
		if (cloth::semantic::hasArrayShape(type)) {
			const LLVMTypeRef word    = LLVMTypeOf(offsets.front());
			LLVMValueRef      indices = LLVMGetUndef(LLVMArrayType2(word, offsets.size()));
			for (unsigned i = 0; i < offsets.size(); ++i) indices = LLVMBuildInsertValue(ir_builder, indices, offsets[i], i, "");
			const LLVMValueRef layout = mf_functions.valueTypes.rowLayout(baseType);
			rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_set_layout",
			           { rowAddress(*root, {}), storeInEntrySlot(indices), LLVMConstInt(word, offsets.size(), false), storeInEntrySlot(result) }, layout);
			if (root->witness) {
				const SlotAddress field = root->address();
				mf_functions.valueTypes.updateGrowableWitness(ir_builder, root->type, field.operand, field.witness);
			}
		} else {
			mf_functions.valueTypes.storeLocal(ir_builder, type, rowAddress(*root, offsets), result, StoragePlace::Slot);
		}
		return true;
	}

	void FunctionLowering::lowerGrowableElementAssignment (const LoweredValue &array, const cloth::IndexExpression &target, cloth::Operator op,
	                                                       const cloth::Expression *value, const cloth::BinaryExpression *compound) {
		const cloth::ResolvedType rt_array = array.type.nullable() ? array.type.element() : array.type;
		const LLVMValueRef        ir_index = lowerExpression(*target.index);
		if (!ir_index) return;
		checkOwner(array.owner);
		const cloth::ResolvedType &rt_index   = bf_body.expressions.at(target.index.get()).types.front();
		const cloth::ResolvedType  rt_element = rt_array.element();
		const LLVMTypeRef          ty_element = mf_functions.valueTypes.slotType(rt_element);
		const growable::Elements   before     = growable::elements(ir_builder, readValue(array, rt_array));
		LLVMValueRef               ir_offset  = sl_scalars.checkedArrayIndex(ir_index, rt_index.unsignedInteger(), before.length);
		const auto cellAt = [&] (const growable::Elements &elements) { return LLVMBuildGEP2(ir_builder, ty_element, elements.data, &ir_offset, 1, ""); };
		if (!compound && !value) {
			lowerUpdate({ .operand = cellAt(before), .type = rt_element, .storage = ValueStorage::MutableSlot }, target, op);
			return;
		}
		LLVMValueRef ir_new = nullptr;
		if (compound) {
			const LLVMValueRef ir_old = readValue({ .operand = cellAt(before), .type = rt_element, .storage = ValueStorage::ReadOnlySlot },
			                                      bf_body.expressions.at(compound->left.get()).types.front());
			ir_new                    = lowerBinary(*compound, ir_old);
			if (ir_new) ir_new = convertValue(ir_new, bf_body.expressions.at(compound).types.front(), rt_element, *compound);
		} else {
			ir_new = lowerAs(*value, rt_element);
		}
		if (!ir_new) return;
		checkOwner(array.owner);
		// The RHS can replace or reallocate the buffer. Keep the coordinate, then check it against the new length.
		const growable::Elements after = growable::elements(ir_builder, readValue(array, rt_array));
		sl_scalars.checkedArrayIndex(ir_offset, true, after.length);
		mf_functions.valueTypes.storeLocal(ir_builder, rt_element, cellAt(after), ir_new);
	}

	void FunctionLowering::lowerSelectedUpdate (const cloth::Expression &target, LLVMValueRef receiver, const cloth::Expression *right,
	                                            const cloth::ExpressionInfo &info) {
		if (!receiver) return;
		const auto &type   = bf_body.expressions.at(&target).types.front();
		const bool  direct = bf_body.isDirectReceiver(target);
		if (rc_write.beforeArguments) checkMemberReceiver(receiver, type, direct, true);
		std::vector<LLVMValueRef> args;
		if (right) {
			const auto        &parameter = mf_functions.signature(*info.symbol, info.instance).parameters.front();
			const LLVMValueRef value     = lowerAs(*right, parameter);
			if (!value) return;
			args.push_back(snapshot(parameter, value));
		}
		checkMemberReceiver(receiver, type, direct, true);
		callMember(*info.symbol, info.instance, receiver, std::move(args));
	}

	LLVMValueRef FunctionLowering::lowerIndexed (const cloth::IndexExpression &index, const cloth::IndexedAccess &access, const cloth::ExpressionInfo &info,
	                                             const cloth::Token *writeOp, const cloth::Expression *right, const cloth::BinaryExpression *compound) {
		const auto        &signature = mf_functions.signature(*access.operation, access.operationInstance);
		const LLVMValueRef receiver  = memberReceiver(*index.array);
		if (!receiver) return nullptr;
		const auto &type   = bf_body.expressions.at(index.array.get()).types.front();
		const bool  direct = bf_body.isDirectReceiver(*index.array);
		const auto  check  = [&] { checkMemberReceiver(receiver, type, direct, true); };
		check();
		LLVMValueRef subscript = lowerAs(*index.index, signature.parameters.front());
		if (!subscript) return nullptr;
		subscript           = snapshot(signature.parameters.front(), subscript);
		const auto validate = [&] {
			check();
			if (access.validator) {
				sl_scalars.requireValidIndex(callMember(*access.validator, access.validatorInstance, receiver, { subscript }));
				check();
			}
		};
		validate();
		if (!writeOp) return callMember(*access.operation, access.operationInstance, receiver, { subscript });
		const auto   op          = writeOp->getOperator();
		const auto  &destination = signature.parameters.at(1);
		LLVMValueRef value       = nullptr;
		if (op == cloth::OAssign) {
			value = lowerAs(*right, destination);
		} else {
			const auto  &getter  = bf_body.expressions.at(&index);
			LLVMValueRef old     = callMember(*getter.symbol, getter.instance, receiver, { subscript });
			const auto  &element = getter.types.front();
			if (info.symbol != access.operation) {
				if (element.classReference()) {
					lowerSelectedUpdate(index, old, right, info);
					return nullptr;
				}
				const LLVMValueRef storage = mf_functions.program.structLayouts.contains(element) ? localSlot(element, old) : nullptr;
				lowerSelectedUpdate(index, storage ? packStructReceiver(storage, {}) : old, right, info);
				if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return nullptr;
				value = convertValue(storage ? mf_functions.valueTypes.loadLocal(ir_builder, element, storage) : old, element, destination, index);
			} else if (compound) {
				value = lowerBinary(*compound, old);
				if (value) value = convertValue(value, bf_body.expressions.at(compound).types.front(), destination, *compound);
			} else {
				const LLVMTypeRef  stored = LLVMTypeOf(old);
				const LLVMValueRef one    = element.floating() ? LLVMConstReal(stored, 1) : LLVMConstInt(stored, 1, false);
				value = convertValue(sl_scalars.binary(op == cloth::OPlusPlus ? cloth::OPlus : cloth::OMinus, old, one, element), element, destination, index);
			}
		}
		if (!value) return nullptr;
		value = snapshot(destination, value);
		validate();
		return callMember(*access.operation, access.operationInstance, receiver, { subscript, value });
	}

	void FunctionLowering::lowerFieldWrite (const cloth::FieldWriteStatement &write) {
		if (!bf_body.writes.contains(&write)) {
			if (const auto *ie_index = dynamic_cast<const cloth::IndexExpression *>(write.target.get()))
				return lowerElementAssignment(*ie_index, write.op.getOperator(), write.value.get(), write.compound.get());
			if (const auto *fa_field = dynamic_cast<const cloth::FieldAccessExpression *>(write.target.get())) {
				if (!bf_body.expressions.at(fa_field->receiver.get()).fallsThrough) {
					lowerExpression(*fa_field->receiver);
					return;
				}
				if (const auto field = lowerField(*fa_field, AddressUse::Write)) {
					if (write.compound) return storeCompound(field->value, *write.compound);
					if (write.value) return storeExpression(field->value, *write.value);
					return lowerUpdate(field->value, *write.target, write.op.getOperator());
				}
			}
		}
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a built-in write to a mutable local struct field",
		                           { { .span = write.target->getSpan(), .text = "unsupported field assignment target" } });
	}

	void FunctionLowering::storeExpression (const LoweredValue &target, const cloth::Expression &value, const cloth::Token *write) {
		if (const LLVMValueRef ir_value = lowerAs(value, target.type)) storeValue(target, ir_value, write);
	}

	void FunctionLowering::storeValue (const LoweredValue &target, LLVMValueRef value, const cloth::Token *write) {
		validateWrite(target.owner);
		if (write) guardBindingConstraint(*write, value);
		if (target.constraint && (target.borrow || !LLVMIsConstant(target.constraint))) {
			const LLVMBasicBlockRef check = appendBlock("constraint.check"), store = appendBlock("constraint.store");
			LLVMBuildCondBr(ir_builder, LLVMBuildIsNotNull(ir_builder, target.constraint, ""), check, store);
			LLVMPositionBuilderAtEnd(ir_builder, check);
			const LLVMValueRef range = LLVMBuildLoad2(ir_builder, RangeValue::constraintType(LLVMTypeOf(value)), target.constraint, "");
			guardConstraintRange(RangeValue::unpack(ir_builder, range), value, target.type);
			LLVMBuildBr(ir_builder, store);
			LLVMPositionBuilderAtEnd(ir_builder, store);
		}
		const SlotAddress address = target.address();
		if (growable::ownsBuffer(target.type))
			assignArray(address.operand, target.type, value, address.witness);
		else
			mf_functions.valueTypes.storeLocal(ir_builder, target.type, address.operand, value, target.place, address.witness);
	}

	void FunctionLowering::storeCompound (const LoweredValue &target, const cloth::BinaryExpression &compound) {
		// Capture the element or field before the right operand can change the target.
		const cloth::ExpressionFacts &ef_facts = bf_body.expressions;
		const LLVMValueRef            ir_old   = readValue(target, ef_facts.at(compound.left.get()).types.front());
		if (const LLVMValueRef ir_new = lowerBinary(compound, ir_old))
			storeValue(target, convertValue(ir_new, ef_facts.at(&compound).types.front(), target.type, compound));
	}

	void FunctionLowering::lowerUpdate (const LoweredValue &target, const cloth::Expression &read, cloth::Operator op, const cloth::Token *write) {
		const cloth::ResolvedType &rt_read  = bf_body.expressions.at(&read).types.front();
		const LLVMValueRef         ir_old   = readValue(target, rt_read);
		const LLVMTypeRef          ty_value = LLVMTypeOf(ir_old);
		const LLVMValueRef         ir_one   = rt_read.floating() ? LLVMConstReal(ty_value, 1.) : LLVMConstInt(ty_value, 1, false);
		const cloth::Operator      o_op     = op == cloth::OPlusPlus ? cloth::OPlus : cloth::OMinus;
		const LLVMValueRef         ir_new   = sl_scalars.binary(o_op, ir_old, ir_one, rt_read);
		const LLVMValueRef         ir_value = convertValue(ir_new, rt_read, target.type, read);
		storeValue(target, ir_value, write);
	}

}
