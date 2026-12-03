// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/class_objects.hpp>
#include <backend/dispatch.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/runtime.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/token.hpp>

namespace backend::detail {
namespace {

using Code         = cde::DiagnosticCode;
namespace growable = growable_array;
namespace rows     = rectangular_array;

bool permitsSlot (const ValueStorage storage, const AddressUse use) {
	if (use == AddressUse::ReadOnly) return storage == ValueStorage::ReadOnlySlot;
	if (use == AddressUse::Write || use == AddressUse::Borrow) return storage == ValueStorage::MutableSlot;
	return storage != ValueStorage::Direct;
}

LLVMTypeRef arrayBorrowType (LLVMModuleRef module) {
	const LLVMContextRef context  = LLVMGetModuleContext(module);
	LLVMTypeRef          fields[] = { LLVMIntPtrTypeInContext(context, LLVMGetModuleDataLayout(module)), LLVMInt64TypeInContext(context) };
	return LLVMStructTypeInContext(context, fields, 2, false);
}

RangeValue constraintRange (const cloth::BindingConstraint &constraint, LLVMTypeRef type) {
	return { .start     = scalarConstant(type, constraint.lower),
		 .end       = scalarConstant(type, constraint.upper),
		 .inclusive = LLVMConstInt(LLVMInt1TypeInContext(LLVMGetTypeContext(type)), constraint.upperInclusive, false) };
}
}

StorageBorrowLayout::StorageBorrowLayout (const cloth::CheckedProgram &program, LLVMModuleRef module) :
        object(program.borrowsObjectFields || !program.nativeModules.empty()) {
	// A separately compiled caller and provider must agree even if only one uses a particular kind of borrow.
	const bool                 native  = !program.nativeModules.empty();
	const LLVMContextRef       context = LLVMGetModuleContext(module);
	const LLVMTypeRef          pointer = LLVMPointerTypeInContext(context, 0);
	std::array<LLVMTypeRef, 3> fields{ object ? structReceiverType(context) : pointer };
	unsigned                   count = 1;
	if (program.borrowsArrayElements || native) {
		arrayField         = count++;
		fields[arrayField] = arrayBorrowType(module);
	}
	if (program.borrowsConstrainedLocals || native) {
		constraintField         = count++;
		fields[constraintField] = pointer;
	}
	if (object || count > 1) type = LLVMStructTypeInContext(context, fields.data(), count, false);
}

const LoweredValue *FunctionLowering::findLocal (const cloth::Token *declaration) const {
	const auto it_local = m_locals.find(declaration);
	return it_local == m_locals.end() ? nullptr : &it_local->second;
}

const LoweredValue *FunctionLowering::namedLocal (const cloth::Expression &expression) const {
	if (const auto *guard = dynamic_cast<const cloth::GuardedReceiver *>(&expression)) {
		const auto it = m_guardedPlaces.find(guard);
		return it == m_guardedPlaces.end() ? nullptr : &it->second;
	}
	if (!dynamic_cast<const cloth::NameExpression *>(&expression)) return nullptr;
	if (lv_self && bf_body.isDirectReceiver(expression)) return &*lv_self;
	return findLocal(bf_body.expressions.at(&expression).binding);
}

LLVMValueRef FunctionLowering::readValue (const LoweredValue &value, const cloth::ResolvedType &view) const {
	if (value.owner.guarded()) checkOwner(value.owner);
	const LLVMValueRef operand = value.address().operand;
	const LLVMValueRef ir_value =
	        value.storage == ValueStorage::Direct ? operand :
	        growable::ownsBuffer(value.type)      ? LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(value.type), operand, "") :
	                                                mf_functions.valueTypes.loadLocal(ir_builder, value.type, operand, value.place);
	// The checked read can see the payload while the local or field still stores the whole nullable.
	return value.type.nullable() && !view.nullable() ? nullable::payload(ir_builder, ir_value) : ir_value;
}

AddressUse FunctionLowering::arrayReadSlot (const cloth::Expression &index) const {
	if (dynamic_cast<const cloth::IntegerLiteral *>(&index) || namedLocal(index)) return AddressUse::Read;
	// A computed subscript can rebind the receiver before a read. Only an immutable slot is safe to borrow.
	return AddressUse::ReadOnly;
}

LLVMValueRef FunctionLowering::tryArrayAddress (const cloth::Expression &array, AddressUse use, ObjectAccess *owner, ReloadPointer *reload,
                                                std::vector<ArrayDimension> *borrowIndices) {
	const auto &info = bf_body.expressions.at(&array);
	if (ir_self && dynamic_cast<const cloth::NameExpression *>(&array) && isStoredField(info.symbol)) {
		if (use == AddressUse::ReadOnly) return nullptr;
		const LoweredValue field = selfField(*info.symbol);
		if (owner) *owner = field.owner;
		if (field.place == StoragePlace::Embedded && !(use == AddressUse::StorageBorrow && growable::supported(info.types.front())))
			return info.types.front().nullable() ? nullptr : mf_functions.valueTypes.arrayData(ir_builder, field.type, field.operand);
		return field.type.nullable() && !info.types.front().nullable() ?
		               nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(field.type.element()), field.operand) :
		               field.operand;
	}
	if (const LoweredValue *lv_local = namedLocal(array)) {
		if (!permitsSlot(lv_local->storage, use)) return nullptr;
		if (owner) *owner = lv_local->owner;
		if (lv_local->type.nullable() && !bf_body.expressions.at(&array).types.front().nullable()) {
			const LLVMTypeRef ty_payload = mf_functions.valueTypes.slotType(lv_local->type.element());
			return nullable::payloadAddress(ir_builder, ty_payload, lv_local->operand);
		}
		return lv_local->operand;
	}
	if (const auto *fa_field = dynamic_cast<const cloth::FieldAccessExpression *>(&array)) {
		const cloth::ExpressionInfo &ei_field = bf_body.expressions.at(&array);
		if (!isStoredField(ei_field.symbol)) return nullptr;
		// A nullable field's tag and cells live in separate storage. Borrow the cells only after a presence proof.
		if (ei_field.types.front().nullable()) return nullptr;
		// Immutable structs are SSA values. Only an addressable root can lend its field buffer.
		const std::optional<LoweredValue> opt_field =
		        lowerField(*fa_field, use == AddressUse::Write && !reload ? AddressUse::Borrow : use, borrowIndices);
		if (!opt_field) return nullptr;
		if (owner) *owner = opt_field->owner;
		const bool descriptor = use == AddressUse::StorageBorrow && growable::supported(ei_field.types.front());
		const auto bufferAt   = [this, type = opt_field->type, place = opt_field->place, descriptor] (LLVMValueRef slot) {
			if (descriptor)
				return type.nullable() ? nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(type.element()), slot) : slot;
			if (type.nullable() && place == StoragePlace::Slot)
				return nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(type.element()), slot);
			return place == StoragePlace::Embedded ? mf_functions.valueTypes.arrayData(ir_builder, type, slot) : slot;
		};
		if (reload && opt_field->reload) *reload = [field = opt_field->reload, bufferAt] { return bufferAt(field().operand); };
		return bufferAt(opt_field->operand);
	}
	if (const auto *ie_row = dynamic_cast<const cloth::IndexExpression *>(&array)) {
		const cloth::ExpressionFacts &ef_facts = bf_body.expressions;
		const cloth::ExpressionInfo  &ei_row   = ef_facts.at(ie_row);
		// A nullable indexed row stores a descriptor beside its tag. Only a proven row lends its cell buffer.
		if (!ei_row.fallsThrough || ei_row.types.front().nullable()) return nullptr;
		ReloadPointer      parent;
		const LLVMValueRef ir_cell = tryIndexAddress(*ie_row, use, owner, reload ? &parent : nullptr, borrowIndices);
		if (!ir_cell) return nullptr;
		const cloth::ResolvedType rt_element = ef_facts.at(ie_row->array.get()).types.front().element();
		const auto                bufferAt   = [this, rt_element] (LLVMValueRef cell) {
                        return arrayElementPlace(rt_element) == StoragePlace::Embedded ? mf_functions.valueTypes.arrayData(ir_builder, rt_element, cell) : cell;
		};
		if (parent) *reload = [parent, bufferAt] { return bufferAt(parent()); };
		return bufferAt(ir_cell);
	}
	return nullptr;
}

LLVMValueRef FunctionLowering::tryIndexAddress (const cloth::IndexExpression &index, AddressUse use, ObjectAccess *owner, ReloadPointer *reload,
                                                std::vector<ArrayDimension> *borrowIndices) {
	const cloth::ExpressionFacts &ef_facts = bf_body.expressions;
	const cloth::ExpressionInfo  &ei_index = ef_facts.at(&index);
	if (!ei_index.fallsThrough || ei_index.indexed || !isBuiltinOperation(ei_index)) return nullptr;
	const cloth::ResolvedType &rt_array = ef_facts.at(index.array.get()).types.front();
	if (growable::supported(rt_array) && use == AddressUse::StorageBorrow && owner) {
		const LLVMValueRef slot = tryArrayAddress(*index.array, use, owner);
		if (!slot) return nullptr;
		checkOwner(*owner);
		const LLVMValueRef       descriptor = LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(rt_array), slot, "");
		const growable::Elements elements   = growable::elements(ir_builder, descriptor);
		const LLVMModuleRef      module     = mf_functions.module;
		const LLVMContextRef     context    = LLVMGetModuleContext(module);
		const LLVMValueRef key = LLVMBuildPtrToInt(ir_builder, elements.data, LLVMIntPtrTypeInContext(context, LLVMGetModuleDataLayout(module)), "");
		const LLVMValueRef generation = callRuntime(ir_builder, module, "cloth_rt_array_borrow", LLVMInt64TypeInContext(context), { key });
		const LLVMValueRef guard[]    = { key, generation };
		owner->arrayBorrow            = packResults(ir_builder, guard);
		// The subscript can run user code. Validate the captured buffer before forming a cell address in it.
		const LLVMValueRef coordinate = lowerExpression(*index.index);
		if (!coordinate) return nullptr;
		checkOwner(*owner);
		const bool   unsignedIndex = ef_facts.at(index.index.get()).types.front().unsignedInteger();
		LLVMValueRef offset        = sl_scalars.checkedArrayIndex(coordinate, unsignedIndex, elements.length);
		return LLVMBuildGEP2(ir_builder, mf_functions.valueTypes.slotType(rt_array.element()), elements.data, &offset, 1, "");
	}
	if (growable::supported(rt_array) && use == AddressUse::Write && reload) {
		const auto root = writableArray(*index.array);
		if (!root) return nullptr;
		const LLVMValueRef coordinate = lowerExpression(*index.index);
		if (!coordinate) return nullptr;
		if (owner) *owner = root->owner;
		const bool        unsignedIndex = ef_facts.at(index.index.get()).types.front().unsignedInteger();
		const LLVMTypeRef cell          = mf_functions.valueTypes.slotType(rt_array.element());
		*reload                         = [this, root = *root, rt_array, coordinate, unsignedIndex, cell] {
                        checkOwner(root.owner);
                        const auto   buffer = growable::elements(ir_builder, readValue(root, rt_array));
                        LLVMValueRef offset = sl_scalars.checkedArrayIndex(coordinate, unsignedIndex, buffer.length);
                        return LLVMBuildGEP2(ir_builder, cell, buffer.data, &offset, 1, "");
		};
		return (*reload)();
	}
	if (!rt_array.arrayExtent() || rows::supported(rt_array)) return nullptr;
	if (use == AddressUse::Read) use = arrayReadSlot(*index.index);
	ReloadPointer      parent;
	const LLVMValueRef ir_outer = tryArrayAddress(*index.array, use, owner, reload ? &parent : nullptr, borrowIndices);
	if (!ir_outer) return nullptr;
	const LLVMTypeRef  ty_outer = mf_functions.valueTypes.slotType(rt_array);
	const LLVMValueRef offset   = lowerArrayOffset(*index.index, ty_outer);
	if (!offset) return nullptr;
	if (owner) checkOwner(*owner);
	if (borrowIndices) {
		const std::uint64_t count = LLVMGetArrayLength2(ty_outer);
		// The checked path identifies literal subscripts. Keep an empty dimension so an unreachable capture never needs a table.
		if (!count || !dynamic_cast<const cloth::IntegerLiteral *>(index.index.get())) borrowIndices->push_back({ .count = count, .index = offset });
	}
	if (parent) {
		*reload = [this, ty_outer, parent, offset] { return arrayElementAddress(ty_outer, parent(), offset); };
		return (*reload)();
	}
	return arrayElementAddress(ty_outer, ir_outer, offset);
}

std::optional<LoweredValue> FunctionLowering::writableArray (const cloth::Expression &array) {
	if (const auto *local = namedLocal(array); local && local->storage == ValueStorage::MutableSlot) return *local;
	if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&array)) return lowerField(*field, AddressUse::Write);
	const auto &info = bf_body.expressions.at(&array);
	if (ir_self && dynamic_cast<const cloth::NameExpression *>(&array) && isStoredField(info.symbol)) return selfField(*info.symbol);
	return std::nullopt;
}

const cloth::Expression &FunctionLowering::indexRoot (const cloth::Expression &expression, std::vector<const cloth::IndexExpression *> &path) const {
	const cloth::Expression *base = &expression;
	while (const auto *index = dynamic_cast<const cloth::IndexExpression *>(base)) {
		const auto &receiver = bf_body.expressions.at(index->array.get());
		if (receiver.types.empty() || !receiver.types.front().array()) break;
		path.push_back(index);
		base = index->array.get();
	}
	return *base;
}

std::optional<LoweredValue> FunctionLowering::lowerField (const cloth::FieldAccessExpression &field, std::optional<AddressUse> addressUse,
                                                          std::vector<ArrayDimension> *borrowIndices) {
	struct FieldStep {
		const cloth::ResolvedType &owner;
		LLVMTypeRef                storage;
		unsigned                   index;
		const cloth::ResolvedType &type;
	};

	const cloth::CheckedProgram &cp_program = mf_functions.program;
	const auto                  &info       = bf_body.expressions.at(&field);
	if (info.symbol && info.symbol->classFieldIndex) {
		if (addressUse == AddressUse::ReadOnly) return std::nullopt;
		const LLVMValueRef handle = lowerExpression(*field.receiver);
		if (!handle) return std::nullopt;
		return objectField(*info.symbol, { .handle = handle, .directSelf = bf_body.isDirectReceiver(*field.receiver) },
		                   &bf_body.expressions.at(field.receiver.get()).types.front());
	}
	ObjectAccess             object;
	const cloth::Expression *e_root = &field;
	std::vector<FieldStep>   v_path;
	while (const auto *fa_step = dynamic_cast<const cloth::FieldAccessExpression *>(e_root)) {
		e_root                                   = fa_step->receiver.get();
		const cloth::ExpressionInfo &ei_receiver = bf_body.expressions.at(e_root);
		if (!ei_receiver.fallsThrough) {
			if (!addressUse) lowerExpression(*e_root);
			return std::nullopt;
		}
		const cloth::Symbol *sym_field = bf_body.expressions.at(fa_step).symbol;
		const LLVMTypeRef ty_struct = ei_receiver.resultKind() == cloth::ResultKind::Single ? mf_functions.valueTypes.get(ei_receiver.types.front()) :
		                                                                                      nullptr;
		if (!sym_field || !std::holds_alternative<const cloth::StructFieldDeclaration *>(sym_field->declaration) || !ty_struct) {
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a struct field with a supported storage type",
			                           { { .span = fa_step->getSpan(), .text = "unsupported field access" } });
		}
		const cloth::StructLayout &sl_layout = cp_program.structLayouts.at(ei_receiver.types.front());
		const std::uint64_t        offset    = sl_layout.fieldOffsets.at(sym_field);
		const unsigned             u_index   = LLVMElementAtOffset(LLVMGetModuleDataLayout(mf_functions.module), ty_struct, offset);
		v_path.push_back({ .owner = ei_receiver.types.front(), .storage = ty_struct, .index = u_index, .type = sl_layout.fields[u_index].type });
		if (!ei_receiver.symbol || !std::holds_alternative<const cloth::StructFieldDeclaration *>(ei_receiver.symbol->declaration)) break;
	}

	const auto *ie_root = dynamic_cast<const cloth::IndexExpression *>(e_root);
	// A read may project a single field when its index leaves the receiver intact.
	ReloadPointer               reload;
	LLVMValueRef ir_operand = ie_root ? tryIndexAddress(*ie_root, addressUse.value_or(AddressUse::Read), &object, &reload, borrowIndices) : nullptr;
	ValueStorage                vs_storage = ValueStorage::Direct;
	bool                        b_nullable = false;
	std::optional<LoweredValue> rootField;
	const auto                 &rootInfo = bf_body.expressions.at(e_root);
	if (isStoredField(rootInfo.symbol)) {
		if (addressUse == AddressUse::ReadOnly) return std::nullopt;
		if (const auto *root = dynamic_cast<const cloth::FieldAccessExpression *>(e_root)) {
			if (auto storage = lowerField(*root, addressUse, borrowIndices)) rootField.emplace(*storage);
		} else if (ir_self && dynamic_cast<const cloth::NameExpression *>(e_root)) {
			rootField.emplace(selfField(*rootInfo.symbol));
		}
	}
	if (const LoweredValue *lv_root = rootField ? &*rootField : namedLocal(*e_root)) {
		object = lv_root->owner;
		if (object.guarded()) checkOwner(object);
		if (addressUse && !permitsSlot(lv_root->storage, *addressUse)) return std::nullopt;
		vs_storage = lv_root->storage;
		ir_operand = lv_root->operand;
		b_nullable = lv_root->type.nullable();
		if (lv_root->reload) reload = [root = lv_root->reload] { return root().operand; };
	} else if (ir_operand) {
		vs_storage = addressUse == AddressUse::Write || addressUse == AddressUse::Borrow ? ValueStorage::MutableSlot : ValueStorage::ReadOnlySlot;
		b_nullable = bf_body.expressions.at(ie_root->array.get()).types.front().element().nullable();
	} else {
		if (addressUse) return std::nullopt;
		ir_operand = lowerExpression(*e_root);
	}
	const bool                 b_address = vs_storage != ValueStorage::Direct;
	const cloth::ResolvedType &rt_field  = v_path.front().type;
	const auto                 project   = [this, path = std::move(v_path), b_address, b_nullable] (LLVMValueRef operand) {
                LLVMValueRef ir_witness = nullptr;
                bool         nullable   = b_nullable;
                for (const FieldStep &fs_step : std::views::reverse(path)) {
                        // A presence proof exposes the payload inside the nullable receiver's storage.
                        if (nullable)
                                operand = b_address ? nullable::payloadAddress(ir_builder, fs_step.storage, operand) : nullable::payload(ir_builder, operand);
                        if (b_address && fs_step.type.nullable() && fs_step.type.element().array())
                                ir_witness = mf_functions.valueTypes.arrayFieldWitness(ir_builder, fs_step.owner, operand, fs_step.index);
                        operand  = b_address ? LLVMBuildStructGEP2(ir_builder, fs_step.storage, operand, fs_step.index, "") :
			                                         LLVMBuildExtractValue(ir_builder, operand, fs_step.index, "");
                        nullable = fs_step.type.nullable();
                }
                const auto &type = path.front().type;
                if (b_address && type.arrayExtent() && !rows::supported(type)) operand = mf_functions.valueTypes.arrayData(ir_builder, type, operand);
                return SlotAddress{ .operand = operand, .witness = ir_witness };
	};
	const SlotAddress first = project(ir_operand);
	LoweredValue      result{ .operand = first.operand,
		                  .type    = rt_field,
		                  .storage = vs_storage,
		                  .place   = first.witness ? StoragePlace::Embedded : StoragePlace::Slot,
		                  .witness = first.witness,
		                  .owner   = object };
	if (reload) result.reload = [project, reload] { return project(reload()); };
	return result;
}

LLVMValueRef FunctionLowering::objectData (ObjectAccess access) const {
	const LLVMTypeRef byte = LLVMInt8TypeInContext(LLVMGetModuleContext(mf_functions.module));
	return objectCall(ir_builder, mf_functions.module, ObjectOperation::Data, { access.handle, LLVMConstInt(byte, access.directSelf, false) });
}

void FunctionLowering::checkOwner (ObjectAccess owner) const {
	if (owner.permission) {
		if (!LLVMIsNull(owner.handle)) objectCall(ir_builder, mf_functions.module, ObjectOperation::CheckBorrow, { owner.handle, owner.permission });
	} else if (owner.handle) {
		std::ignore = objectData(owner);
	}
	if (owner.arrayBorrow && !LLVMIsNull(owner.arrayBorrow)) {
		const LLVMModuleRef module = mf_functions.module;
		callRuntime(ir_builder, module, "cloth_rt_array_check_borrow", LLVMVoidTypeInContext(LLVMGetModuleContext(module)),
		            { LLVMBuildExtractValue(ir_builder, owner.arrayBorrow, 0, ""), LLVMBuildExtractValue(ir_builder, owner.arrayBorrow, 1, "") });
	}
}

void FunctionLowering::validateWrite (const ObjectAccess &owner) const {
	if (owner.guarded() || rc_write.atAccess) checkOwner(owner);
}

LoweredValue FunctionLowering::objectField (const cloth::Symbol &field, const ObjectAccess &access, const cloth::ResolvedType *receiver) const {
	const ClassStorage &owner   = mf_functions.objects.declaringLayout(receiver ? *receiver : rt_self, field);
	const LLVMValueRef  storage = objectData(access);
	return { .operand = mf_functions.objects.fieldAddress(ir_builder, storage, owner, field),
		 .type    = mf_functions.objects.fieldType(owner, field),
		 .storage = ValueStorage::MutableSlot,
		 .owner   = access };
}

LoweredValue FunctionLowering::selfField (const cloth::Symbol &field) const {
	if (!lv_self) return objectField(field, { .handle = ir_self, .directSelf = true });
	checkOwner(lv_self->owner);
	const auto        &layout  = mf_functions.program.structLayouts.at(rt_self);
	const LLVMTypeRef  storage = mf_functions.valueTypes.get(rt_self);
	const unsigned     index   = LLVMElementAtOffset(LLVMGetModuleDataLayout(mf_functions.module), storage, layout.fieldOffsets.at(&field));
	const auto        &type    = layout.fields.at(index).type;
	LLVMValueRef       address = LLVMBuildStructGEP2(ir_builder, storage, lv_self->operand, index, "");
	const LLVMValueRef witness =
	        type.nullable() && type.element().array() ? mf_functions.valueTypes.arrayFieldWitness(ir_builder, rt_self, lv_self->operand, index) : nullptr;
	if (type.arrayExtent() && !rows::supported(type)) address = mf_functions.valueTypes.arrayData(ir_builder, type, address);
	return { .operand = address,
		 .type    = type,
		 .storage = ValueStorage::MutableSlot,
		 .place   = witness ? StoragePlace::Embedded : StoragePlace::Slot,
		 .witness = witness,
		 .owner   = lv_self->owner };
}

LLVMValueRef FunctionLowering::fixedBorrowRecord (const cloth::BorrowTarget &target, std::span<const ArrayDimension> dimensions) {
	const LLVMTypeRef record = mf_functions.borrows.type;
	// A zero extent always takes the bounds-error path before the record can be used.
	if (std::ranges::any_of(dimensions, [] (const ArrayDimension &dimension) { return dimension.count == 0; }))
		return allocateEntrySlot(ir_builder, record);
	// The local's physical slot distinguishes separate expansions of a deferred body. The path identifies its fields and literal indices.
	LLVMValueRef &slots = m_fixedArrayBorrowRecords[{ findLocal(target.aggregateRoot)->operand, target.path }];
	if (!slots) {
		std::uint64_t capacity = mf_functions.program.layout.maximumSize() / LLVMABISizeOfType(LLVMGetModuleDataLayout(mf_functions.module), record);
		LLVMTypeRef   records  = record;
		for (const auto &dimension : std::views::reverse(dimensions)) {
			if (dimension.count > capacity)
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Fixed-array borrow records exceed the target address space",
				                           { { .span = target.aggregateRoot->getSpan(), .text = "array storage is rooted here" } });
			capacity /= dimension.count;
			records = LLVMArrayType2(records, dimension.count);
		}
		slots = allocateEntrySlot(ir_builder, records);
	}
	std::vector<LLVMValueRef> indices{ LLVMConstNull(LLVMTypeOf(dimensions.front().index)) };
	for (const auto &dimension : dimensions) indices.push_back(dimension.index);
	return LLVMBuildGEP2(ir_builder, LLVMGetAllocatedType(slots), slots, indices.data(), static_cast<unsigned>(indices.size()), "");
}

LLVMValueRef FunctionLowering::storageAddress (const cloth::Expression &source) {
	const auto &info = bf_body.expressions.at(&source);
	if (!info.fallsThrough) {
		lowerExpression(source);
		return nullptr;
	}
	if (const auto *call = dynamic_cast<const cloth::CallExpression *>(&source)) return lowerCall(*call);
	if (const auto *branch = dynamic_cast<const cloth::IfExpression *>(&source)) return lowerIf(*branch, true, info.types);
	std::vector<ArrayDimension> dimensions;
	auto                       *borrowIndices = mf_functions.borrows.type && info.storage && info.storage->target.aggregateRoot ? &dimensions : nullptr;
	const auto                  address       = [&] (const LoweredValue &slot) {
		if (slot.borrow) {
			checkOwner(slot.owner);
			return slot.borrow;
		}
		const StorageBorrowLayout &layout = mf_functions.borrows;
		if (!layout.type) return slot.operand;
		const LLVMValueRef base        = layout.object ? packStructReceiver(slot.operand, slot.owner) : slot.operand;
		LLVMValueRef       descriptor  = LLVMBuildInsertValue(ir_builder, LLVMGetUndef(layout.type), base, 0, "");
		const auto         insertGuard = [&] (unsigned field, LLVMValueRef guard) {
			if (field) {
				if (!guard) guard = LLVMConstNull(LLVMStructGetTypeAtIndex(layout.type, field));
				descriptor = LLVMBuildInsertValue(ir_builder, descriptor, guard, field, "");
			}
		};
		insertGuard(layout.arrayField, slot.owner.arrayBorrow);
		insertGuard(layout.constraintField, slot.constraint);
		if (std::ranges::all_of(dimensions, [] (const ArrayDimension &dimension) { return LLVMIsAConstantInt(dimension.index); }))
			return storeInEntrySlot(descriptor);
		const LLVMValueRef record = fixedBorrowRecord(info.storage->target, dimensions);
		LLVMBuildStore(ir_builder, descriptor, record);
		return record;
	};
	if (dynamic_cast<const cloth::UnaryExpression *>(&source)) {
		const auto slot = indirectSlot(source);
		return slot ? address(*slot) : nullptr;
	}
	if (const auto *local = namedLocal(source)) return address(*local);
	if (const auto *index = dynamic_cast<const cloth::IndexExpression *>(&source)) {
		ObjectAccess owner;
		if (const LLVMValueRef cell = tryIndexAddress(*index, AddressUse::StorageBorrow, &owner, nullptr, borrowIndices))
			return address({ .operand = cell, .type = info.types.front(), .storage = ValueStorage::MutableSlot, .owner = owner });
	} else if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&source)) {
		if (const auto slot = lowerField(*field, AddressUse::StorageBorrow, borrowIndices)) return address(*slot);
	} else if (isStoredField(info.symbol)) {
		return address(selfField(*info.symbol));
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Borrow requires a stored binding, field, or array element",
	                           { { .span = source.getSpan(), .text = "borrow here" } });
}

LoweredValue FunctionLowering::borrowedSlot (LLVMValueRef borrow, const cloth::ResolvedType &type, bool writable) const {
	LoweredValue slot{ .operand = borrow, .type = type, .storage = writable ? ValueStorage::MutableSlot : ValueStorage::ReadOnlySlot, .borrow = borrow };
	const StorageBorrowLayout &layout = mf_functions.borrows;
	if (!layout.type) return slot;
	const LLVMValueRef descriptor = LLVMBuildLoad2(ir_builder, layout.type, borrow, "");
	const LLVMValueRef base       = LLVMBuildExtractValue(ir_builder, descriptor, 0, "");
	slot.operand                  = base;
	if (layout.object) {
		slot.operand          = LLVMBuildExtractValue(ir_builder, base, 0, "");
		slot.owner.handle     = LLVMBuildExtractValue(ir_builder, base, 1, "");
		slot.owner.permission = LLVMBuildExtractValue(ir_builder, base, 2, "");
	}
	if (layout.arrayField) slot.owner.arrayBorrow = LLVMBuildExtractValue(ir_builder, descriptor, layout.arrayField, "");
	if (layout.constraintField && writable && (type.integer() || type.floating()))
		slot.constraint = LLVMBuildExtractValue(ir_builder, descriptor, layout.constraintField, "");
	return slot;
}

std::optional<LoweredValue> FunctionLowering::indirectSlot (const cloth::Expression &source) {
	const auto        *call    = dynamic_cast<const cloth::CallExpression *>(&source);
	const LLVMValueRef address = call ? lowerCall(*call) : lowerExpression(*static_cast<const cloth::UnaryExpression &>(source).operand);
	if (!address) return std::nullopt;
	const auto &storage = bf_body.expressions.at(&source).storage;
	if (!storage)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Indirect access requires a checked storage type",
		                           { { .span = source.getSpan(), .text = "storage access here" } });
	return borrowedSlot(address, storage->type, storage->writable);
}

std::optional<LoweredValue> FunctionLowering::structPlace (const cloth::Expression &source) {
	const auto &info = bf_body.expressions.at(&source);
	const auto &view = info.types.front();
	// A presence proof can narrow the expression while the place still contains its tag.
	const auto borrow = [&] (LLVMValueRef address, bool nullable, const ObjectAccess &owner) -> LoweredValue {
		if (nullable && !view.nullable()) address = nullable::payloadAddress(ir_builder, mf_functions.valueTypes.get(view), address);
		return { .operand = address, .type = view, .storage = ValueStorage::MutableSlot, .owner = owner };
	};
	if (const auto *local = namedLocal(source)) {
		if (local->storage == ValueStorage::MutableSlot) return borrow(local->operand, local->type.nullable(), local->owner);
	} else if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&source); field && isStoredField(info.symbol)) {
		if (const auto place = lowerField(*field, AddressUse::Borrow)) return borrow(place->operand, place->type.nullable(), place->owner);
	} else if (ir_self && dynamic_cast<const cloth::NameExpression *>(&source) && isStoredField(info.symbol)) {
		const auto place = selfField(*info.symbol);
		return borrow(place.operand, place.type.nullable(), place.owner);
	} else if (const auto *index = dynamic_cast<const cloth::IndexExpression *>(&source); index && !info.indexed && isBuiltinOperation(info)) {
		ObjectAccess owner;
		if (const LLVMValueRef address = tryIndexAddress(*index, AddressUse::Borrow, &owner))
			return borrow(address, bf_body.expressions.at(index->array.get()).types.front().element().nullable(), owner);
	}
	return std::nullopt;
}

LLVMValueRef FunctionLowering::storeInEntrySlot (LLVMValueRef value) const {
	const LLVMValueRef ir_slot = allocateEntrySlot(ir_builder, LLVMTypeOf(value));
	LLVMBuildStore(ir_builder, value, ir_slot);
	return ir_slot;
}

const LoweredValue &FunctionLowering::bindReference (const cloth::Token &name, LLVMValueRef address, bool writable) {
	m_locals.erase(&name);
	const LoweredValue &slot = m_locals.emplace(&name, borrowedSlot(address, bf_body.localTypes.at(&name), writable)).first->second;
	checkOwner(slot.owner);
	return slot;
}

const LoweredValue &FunctionLowering::bindLocal (const cloth::Token &name, const cloth::ResolvedType &type, LLVMValueRef value, bool isMutable) {
	if (type.reference()) return bindReference(name, value, isMutable);
	ValueStorage vs_storage = ValueStorage::MutableSlot;
	if (!isMutable) {
		const bool needsSlot = bf_body.referencedLocals.contains(&name) || cloth::semantic::hasArrayShape(type) ||
		                       mf_functions.valueTypes.ownsBuffers(type);
		vs_storage = needsSlot ? ValueStorage::ReadOnlySlot : ValueStorage::Direct;
	}
	LLVMValueRef bounds = nullptr;
	if (isMutable && mf_functions.borrows.constraintField && bf_body.referencedLocals.contains(&name)) {
		const auto constraint = bf_body.bindingConstraints.find(&name);
		if (constraint != bf_body.bindingConstraints.end()) {
			const LLVMValueRef range = constraintRange(constraint->second, LLVMTypeOf(value)).pack(ir_builder);
			bounds                   = LLVMAddGlobal(mf_functions.module, LLVMTypeOf(range), "cloth.binding.range");
			LLVMSetInitializer(bounds, range);
			LLVMSetLinkage(bounds, LLVMPrivateLinkage);
			LLVMSetGlobalConstant(bounds, true);
			LLVMSetUnnamedAddress(bounds, LLVMGlobalUnnamedAddr);
		}
	}
	if (vs_storage != ValueStorage::Direct) value = localSlot(type, value, ArrayLifetimes::Kind::Local);
	// A deferred block can bind the same declaration at several read sites.
	m_locals.erase(&name);
	return m_locals.emplace(&name, LoweredValue{ .operand = value, .type = type, .storage = vs_storage, .constraint = bounds }).first->second;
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
	bl_builtins.guard(LLVMBuildNot(ir_builder, rangeContains(range, value, type), ""), "binding constraint violated");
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
		const auto lv_array = writableArray(*target.array);
		if (!lv_array || lv_array->storage != ValueStorage::MutableSlot)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a writable growable array local",
			                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
		return lowerGrowableElementAssignment(*lv_array, target, op, value, compound);
	}
	ObjectAccess       owner;
	ReloadPointer      reload;
	const LLVMValueRef ir_buffer = rt_array.array() ? tryArrayAddress(*target.array, AddressUse::Write, &owner, &reload) : nullptr;
	if (!ir_buffer)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a mutable fixed-size array for this assignment",
		                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
	const LLVMTypeRef  ty_array  = mf_functions.valueTypes.slotType(rt_array);
	const LLVMValueRef ir_offset = lowerArrayOffset(*target.index, ty_array);
	if (!ir_offset) return;
	checkOwner(owner);
	const LLVMValueRef        ir_address = arrayElementAddress(ty_array, reload ? reload() : ir_buffer, ir_offset);
	const cloth::ResolvedType rt_element = rt_array.element();
	LoweredValue              lv_element{
		             .operand = ir_address, .type = rt_element, .storage = ValueStorage::MutableSlot, .place = arrayElementPlace(rt_element), .owner = owner
	};
	if (reload)
		lv_element.reload = [this, ty_array, reload, ir_offset] {
			return SlotAddress{ .operand = arrayElementAddress(ty_array, reload(), ir_offset) };
		};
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
		const auto cells = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot, ""));
		sl_scalars.checkedArrayIndex(offset, true, cells.length);
		type = type.element();
		slot = LLVMBuildGEP2(ir_builder, types.localType(type), cells.data, &offset, 1, "");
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
		const auto   cells     = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot, ""));
		const auto  &indexType = bf_body.expressions.at(index->index.get()).types.front();
		LLVMValueRef offset    = sl_scalars.checkedArrayIndex(raw, indexType.unsignedInteger(), cells.length);
		offsets.push_back(offset);
		type = type.element();
		slot = LLVMBuildGEP2(ir_builder, types.localType(type), cells.data, &offset, 1, "");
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
	const auto root = writableArray(base);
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
		const LLVMValueRef old = readValue({ .operand = cell, .type = type, .storage = ValueStorage::ReadOnlySlot },
		                                   bf_body.expressions.at(compound->left.get()).types.front());
		result                 = lowerBinary(*compound, old);
		if (result) result = convertValue(result, bf_body.expressions.at(compound).types.front(), type, *compound);
	} else if (value) {
		result = lowerAs(*value, type);
	} else {
		lowerUpdate({ .operand = cell, .type = type, .storage = ValueStorage::MutableSlot }, target, op);
		return true;
	}
	if (!result) return true;
	if (type.array()) {
		const LLVMValueRef offset = offsets.back();
		offsets.pop_back();
		auto parent = type;
		parent.suffixes.emplace_back(cloth::ArraySuffix{});
		const auto layout = rows::layout(mf_functions.module, mf_functions.program, parent);
		rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_set",
		           { rowAddress(*root, offsets), offset, storeInEntrySlot(result), layout.rank, layout.stride, layout.alignment });
		if (root->witness) {
			const SlotAddress field = root->address();
			mf_functions.valueTypes.updateGrowableWitness(ir_builder, root->type, field.operand, field.witness);
		}
	} else {
		LLVMBuildStore(ir_builder, result, rowAddress(*root, offsets));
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
			value = convertValue(sl_scalars.binary(op == cloth::OPlusPlus ? cloth::OPlus : cloth::OMinus, old, one, element), element, destination,
			                     index);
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
			if (const std::optional<LoweredValue> opt_field = lowerField(*fa_field, AddressUse::Write)) {
				if (write.compound) return storeCompound(*opt_field, *write.compound);
				if (write.value) return storeExpression(*opt_field, *write.value);
				return lowerUpdate(*opt_field, *write.target, write.op.getOperator());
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
	if (target.borrow && target.constraint) {
		const LLVMBasicBlockRef check = appendBlock("constraint.check"), store = appendBlock("constraint.store");
		LLVMBuildCondBr(ir_builder, LLVMBuildIsNotNull(ir_builder, target.constraint, ""), check, store);
		LLVMPositionBuilderAtEnd(ir_builder, check);
		const LLVMValueRef range = LLVMBuildLoad2(ir_builder, RangeValue::type(LLVMTypeOf(value)), target.constraint, "");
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

LLVMValueRef FunctionLowering::localSlot (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind) {
	auto &types = mf_functions.valueTypes;
	if (growable::ownsBuffer(type)) return ownArray(type, value, kind);
	if (!types.ownsBuffers(type)) return types.allocateLocal(ir_builder, type, value);
	const LLVMTypeRef  stored = types.slotType(type);
	const LLVMValueRef slot   = al_arrays.own(stored, kind, false, types.bufferDisposer(type, StoragePlace::Slot));
	types.initializeSlot(ir_builder, type, slot, value);
	return slot;
}

LLVMValueRef FunctionLowering::snapshot (const cloth::ResolvedType &type, LLVMValueRef value) {
	if (!mf_functions.valueTypes.ownsBuffers(type)) return value;
	const LLVMValueRef ir_slot = ownArray(type, value, ArrayLifetimes::Kind::Temporary);
	return LLVMBuildLoad2(ir_builder, LLVMTypeOf(value), ir_slot, "");
}

LLVMValueRef FunctionLowering::adoptResults (LLVMValueRef value, ResultView types) {
	// The callee transferred each result buffer. Register it even when the caller discards the result.
	for (std::size_t st_slot = 0; st_slot < types.size(); ++st_slot) {
		if (!mf_functions.valueTypes.ownsBuffers(types[st_slot])) continue;
		const LLVMValueRef ir_buffer = selectResult(ir_builder, value, types.size(), st_slot);
		const LLVMValueRef ir_owner  = allocateArrayOwner(types[st_slot], ArrayLifetimes::Kind::Temporary);
		LLVMBuildStore(ir_builder, ir_buffer, ir_owner);
	}
	return value;
}

}
