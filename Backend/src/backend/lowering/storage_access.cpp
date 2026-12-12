// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/class_objects.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/nullable_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/runtime.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <cloth/object.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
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
		namespace rows     = rectangular_array;

		bool permitsSlot (const LoweredValue &slot, const AddressUse use) {
			// A read-only heap owner's scope can end while a later operand is being evaluated.
			if (use == AddressUse::ReadOnly) return slot.storage == ValueStorage::ReadOnlySlot && !slot.owner.guarded();
			if (use == AddressUse::Write || use == AddressUse::Borrow) return slot.storage == ValueStorage::MutableSlot;
			return slot.storage != ValueStorage::Direct;
		}

		bool isStorageBorrow (AddressUse use) {
			return use == AddressUse::StorageBorrow || use == AddressUse::RepeatedFixedBorrow;
		}

		// A subsequent write must apply the same projection to the reloaded base.
		template <typename Projection> void projectArrayAddress (ArrayAddress &address, Projection project) {
			address.operand = project(address.operand);
			if (address.reload)
				address.reload = [base = std::move(address.reload), project = std::move(project)] { return SlotAddress{ .operand = project(base().operand) }; };
		}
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

	std::optional<ArrayAddress> FunctionLowering::tryArrayAddress (const cloth::Expression &array, ArrayAccess access) {
		const auto      &info = bf_body.expressions.at(&array);
		const AddressUse use  = access.use;
		const bool       descriptor = (use == AddressUse::Borrow && growable::ownsBuffer(info.types.front())) ||
		                              (isStorageBorrow(use) && growable::supported(info.types.front()));
		if (ir_self && dynamic_cast<const cloth::NameExpression *>(&array) && isStoredField(info.symbol)) {
			if (use == AddressUse::ReadOnly) return std::nullopt;
			const LoweredValue field   = selfField(*info.symbol);
			LLVMValueRef       operand = field.operand;
			if (field.place == StoragePlace::Embedded && !descriptor) {
				if (info.types.front().nullable()) return std::nullopt;
				operand = mf_functions.valueTypes.arrayData(ir_builder, field.type, operand);
			} else if (field.type.nullable() && !info.types.front().nullable()) {
				operand = nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(field.type.element()), operand);
			}
			return ArrayAddress{ .operand = operand, .owner = field.owner };
		}
		if (const LoweredValue *local = namedLocal(array)) {
			if (!permitsSlot(*local, use)) return std::nullopt;
			LLVMValueRef operand = local->operand;
			if (local->type.nullable() && !info.types.front().nullable()) {
				const LLVMTypeRef payload = mf_functions.valueTypes.slotType(local->type.element());
				operand                   = nullable::payloadAddress(ir_builder, payload, operand);
			}
			return ArrayAddress{ .operand = operand, .owner = local->owner };
		}
		if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&array)) {
			// A nullable field's tag and cells live in separate storage. Borrow the cells only after a presence proof.
			if (!isStoredField(info.symbol) || info.types.front().nullable()) return std::nullopt;
			auto selected = lowerField(*field, use);
			if (!selected) return std::nullopt;
			auto        &slot = selected->value;
			ArrayAddress address{
				.operand = slot.operand, .owner = slot.owner, .reload = std::move(slot.reload), .borrowDimensions = std::move(selected->borrowDimensions)
			};
			projectArrayAddress(address, [this, type = slot.type, place = slot.place, descriptor] (LLVMValueRef operand) {
				if (descriptor || place == StoragePlace::Slot)
					return type.nullable() ? nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(type.element()), operand) : operand;
				return place == StoragePlace::Embedded ? mf_functions.valueTypes.arrayData(ir_builder, type, operand) : operand;
			});
			return address;
		}
		if (const auto *row = dynamic_cast<const cloth::IndexExpression *>(&array)) {
			// A nullable indexed row stores a descriptor beside its tag. Only a proven row lends its cell buffer.
			if (!info.fallsThrough || info.types.front().nullable()) return std::nullopt;
			auto cell = tryIndexAddress(*row, access);
			if (!cell) return std::nullopt;
			const auto element = bf_body.expressions.at(row->array.get()).types.front().element();
			if (arrayElementPlace(element) == StoragePlace::Embedded)
				projectArrayAddress(*cell, [this, element] (LLVMValueRef operand) { return mf_functions.valueTypes.arrayData(ir_builder, element, operand); });
			return cell;
		}
		return std::nullopt;
	}

	std::optional<ArrayAddress> FunctionLowering::tryIndexAddress (const cloth::IndexExpression &index, ArrayAccess access) {
		const cloth::ExpressionFacts &facts = bf_body.expressions;
		const auto                   &info  = facts.at(&index);
		if (!info.fallsThrough || info.indexed || !isBuiltinOperation(info)) return std::nullopt;
		const auto &type = facts.at(index.array.get()).types.front();
		if (type.array() && (access.use == AddressUse::Write || access.use == AddressUse::Borrow)) {
			std::vector<const cloth::IndexExpression *> path;
			const auto                                 &base = indexRoot(index, path);
			const auto                                 &baseType = facts.at(&base).types.front();
			if (access.use == AddressUse::Borrow && growable::ownsBuffer(baseType)) return borrowArrayReceiver(base, path);
			if (access.use == AddressUse::Write && rows::supported(baseType)) {
				const auto root = writableAggregate(base);
				if (!root) return std::nullopt;
				// Even a fixed-length row in a growable matrix has a descriptor. Retain the coordinates across writes.
				std::vector<LLVMValueRef> offsets;
				const LLVMValueRef        cell = rowOffsets(*root, path, offsets);
				if (!cell) return std::nullopt;
				ReloadSlot reload = [this, root = *root, offsets = std::move(offsets)] { return SlotAddress{ .operand = rowAddress(root, offsets) }; };
				return ArrayAddress{ .operand = cell, .owner = root->owner, .reload = std::move(reload) };
			}
		}
		if (growable::supported(type) && isStorageBorrow(access.use)) {
			auto slot = tryArrayAddress(*index.array, { .use = AddressUse::StorageBorrow });
			if (!slot) return std::nullopt;
			checkOwner(slot->owner);
			const LLVMValueRef       descriptor = LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(type), slot->operand, "");
			const growable::Elements elements   = growable::elements(ir_builder, descriptor);
			const LLVMModuleRef      module     = mf_functions.module;
			const LLVMContextRef     context    = LLVMGetModuleContext(module);
			const LLVMValueRef       key = LLVMBuildPtrToInt(ir_builder, elements.data, LLVMIntPtrTypeInContext(context, LLVMGetModuleDataLayout(module)), "");
			const LLVMValueRef       generation = callRuntime(ir_builder, module, "cloth_rt_array_borrow", LLVMInt64TypeInContext(context), { key });
			const LLVMValueRef       guard[]    = { key, generation };
			slot->owner.arrayBorrow             = packResults(ir_builder, guard);
			// The subscript can run user code. Validate the captured buffer before forming a cell address in it.
			const LLVMValueRef coordinate = lowerExpression(*index.index);
			if (!coordinate) return std::nullopt;
			checkOwner(slot->owner);
			const bool   unsignedIndex = facts.at(index.index.get()).types.front().unsignedInteger();
			LLVMValueRef offset        = sl_scalars.checkedArrayIndex(coordinate, unsignedIndex, elements.length);
			return ArrayAddress{ .operand = LLVMBuildGEP2(ir_builder, mf_functions.valueTypes.slotType(type.element()), elements.data, &offset, 1, ""),
			                     .owner   = slot->owner };
		}
		if (growable::supported(type) && access.use == AddressUse::Write) {
			const auto root = writableAggregate(*index.array);
			if (!root) return std::nullopt;
			const LLVMValueRef coordinate = lowerExpression(*index.index);
			if (!coordinate) return std::nullopt;
			const bool        unsignedIndex = facts.at(index.index.get()).types.front().unsignedInteger();
			const LLVMTypeRef cell          = mf_functions.valueTypes.slotType(type.element());
			ReloadSlot        reload        = [this, root = *root, type, coordinate, unsignedIndex, cell] {
				checkOwner(root.owner);
				const auto   buffer = growable::elements(ir_builder, readValue(root, type));
				LLVMValueRef offset = sl_scalars.checkedArrayIndex(coordinate, unsignedIndex, buffer.length);
				return SlotAddress{ .operand = LLVMBuildGEP2(ir_builder, cell, buffer.data, &offset, 1, "") };
			};
			return ArrayAddress{ .operand = reload().operand, .owner = root->owner, .reload = std::move(reload) };
		}
		if (!type.arrayExtent() || rows::supported(type)) return std::nullopt;
		if (access.use == AddressUse::Read) access.use = arrayReadSlot(*index.index);
		auto array = tryArrayAddress(*index.array, access);
		if (!array) return std::nullopt;
		return fixedElementAddress(std::move(*array), mf_functions.valueTypes.slotType(type), index, access);
	}

	std::optional<ArrayAddress> FunctionLowering::borrowArrayReceiver (const cloth::Expression &base, std::span<const cloth::IndexExpression *const> path) {
		auto slot = tryArrayAddress(base, { .use = AddressUse::Borrow });
		if (!slot) return std::nullopt;
		const auto module  = mf_functions.module;
		const auto context = LLVMGetModuleContext(module);
		const auto word    = LLVMIntPtrTypeInContext(context, LLVMGetModuleDataLayout(module));
		const auto handle = LLVMInt64TypeInContext(context), byte = LLVMInt8TypeInContext(context);
		// Match ClothArrayReceiverBorrow. Each enclosing buffer must stay live until the call returns.
		LLVMTypeRef fields[] = { handle, handle, word, LLVMPointerTypeInContext(context, 0), byte };
		const auto  record   = LLVMStructTypeInContext(context, fields, 5, false);
		auto       &types    = mf_functions.valueTypes;
		auto        type     = rows::openType(bf_body.expressions.at(&base).types.front());
		checkOwner(slot->owner);
		for (const auto *index : std::views::reverse(path)) {
			if (type.nullable()) {
				type          = type.element();
				slot->operand = nullable::payloadAddress(ir_builder, types.localType(type), slot->operand);
			}
			const auto  cells     = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot->operand, ""));
			const auto &parent    = slot->owner;
			const auto  owner     = callRuntime(ir_builder, module, "cloth_rt_array_borrow_receiver", handle,
			                                    { allocateEntrySlot(ir_builder, record), parent.handle ? parent.handle : LLVMConstNull(handle),
			                                      parent.permission ? parent.permission : LLVMConstInt(byte, parent.directSelf, false),
			                                      LLVMBuildPtrToInt(ir_builder, cells.data, word, "") });
			slot->owner           = { .handle = owner, .permission = LLVMConstInt(byte, ClothBorrowArrayReceiver, false) };
			const auto coordinate = lowerExpression(*index->index);
			if (!coordinate) return std::nullopt;
			checkOwner(slot->owner);
			const bool   unsignedIndex = bf_body.expressions.at(index->index.get()).types.front().unsignedInteger();
			LLVMValueRef offset        = sl_scalars.checkedArrayIndex(coordinate, unsignedIndex, cells.length);
			type                       = type.element();
			slot->operand              = LLVMBuildGEP2(ir_builder, types.slotType(type), cells.data, &offset, 1, "");
		}
		return slot;
	}

	std::optional<ArrayAddress> FunctionLowering::fixedElementAddress (ArrayAddress array, LLVMTypeRef type, const cloth::IndexExpression &index,
	                                                                   ArrayAccess access) {
		const LLVMValueRef offset = lowerArrayOffset(*index.index, type);
		if (!offset) return std::nullopt;
		if (!access.immediateRead) checkOwner(array.owner);
		if (access.use == AddressUse::RepeatedFixedBorrow) {
			const std::uint64_t count = LLVMGetArrayLength2(type);
			// The borrow record key already includes constant coordinates. An empty dimension never needs a table.
			const auto &path = bf_body.expressions.at(&index).storage->target.path;
			if (!count || std::holds_alternative<cloth::UnknownIndex>(path.back())) array.borrowDimensions.push_back({ .count = count, .index = offset });
		}
		// The subscript may have replaced an enclosing growable buffer.
		if (array.reload) array.operand = array.reload().operand;
		projectArrayAddress(array, [this, type, offset] (LLVMValueRef base) { return arrayElementAddress(type, base, offset); });
		return array;
	}

	std::optional<LoweredValue> FunctionLowering::writableAggregate (const cloth::Expression &source) {
		const auto &info = bf_body.expressions.at(&source);
		if (info.finalField) return std::nullopt;
		if (const auto *local = namedLocal(source); local && local->storage == ValueStorage::MutableSlot) return *local;
		if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&source); field && isStoredField(info.symbol)) {
			if (auto selected = lowerField(*field, AddressUse::Write)) return std::move(selected->value);
			return std::nullopt;
		}
		if (ir_self && dynamic_cast<const cloth::NameExpression *>(&source) && isStoredField(info.symbol)) return selfField(*info.symbol);
		const auto *index = dynamic_cast<const cloth::IndexExpression *>(&source);
		if (!index || info.indexed) return std::nullopt;
		auto cell = tryIndexAddress(*index, { .use = AddressUse::Write });
		if (!cell) return std::nullopt;
		const auto &view = info.types.front();
		if (!view.nullable() && bf_body.expressions.at(index->array.get()).types.front().element().nullable()) {
			const LLVMTypeRef payload = mf_functions.valueTypes.get(view);
			projectArrayAddress(*cell, [this, payload] (LLVMValueRef slot) { return nullable::payloadAddress(ir_builder, payload, slot); });
		}
		return LoweredValue{
			.operand = cell->operand, .type = view, .storage = ValueStorage::MutableSlot, .owner = cell->owner, .reload = std::move(cell->reload)
		};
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

	std::optional<SelectedField> FunctionLowering::lowerField (const cloth::FieldAccessExpression &field, std::optional<AddressUse> addressUse) {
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
			return SelectedField{ .value = objectField(*info.symbol, { .handle = handle, .directSelf = bf_body.isDirectReceiver(*field.receiver) },
			                                           &bf_body.expressions.at(field.receiver.get()).types.front()) };
		}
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
			const LLVMTypeRef    ty_struct = ei_receiver.resultKind() == cloth::ResultKind::Single ? mf_functions.valueTypes.get(ei_receiver.types.front()) :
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
		auto                         indexed    = ie_root ? tryIndexAddress(*ie_root, { .use = addressUse.value_or(AddressUse::Read) }) : std::nullopt;
		LLVMValueRef                 ir_operand = nullptr;
		ObjectAccess                 object;
		ReloadSlot                   reload;
		std::vector<ArrayDimension>  dimensions;
		ValueStorage                 vs_storage = ValueStorage::Direct;
		bool                         b_nullable = false;
		std::optional<SelectedField> rootField;
		const auto                  &rootInfo = bf_body.expressions.at(e_root);
		if (isStoredField(rootInfo.symbol)) {
			if (addressUse == AddressUse::ReadOnly) return std::nullopt;
			if (const auto *root = dynamic_cast<const cloth::FieldAccessExpression *>(e_root)) {
				if (auto selected = lowerField(*root, addressUse)) rootField.emplace(std::move(*selected));
			} else if (ir_self && dynamic_cast<const cloth::NameExpression *>(e_root)) {
				rootField.emplace(SelectedField{ .value = selfField(*rootInfo.symbol) });
			}
		}
		if (const LoweredValue *lv_root = rootField ? &rootField->value : namedLocal(*e_root)) {
			object = lv_root->owner;
			if (object.guarded()) checkOwner(object);
			if (addressUse && !permitsSlot(*lv_root, *addressUse)) return std::nullopt;
			vs_storage = lv_root->storage;
			ir_operand = lv_root->operand;
			b_nullable = lv_root->type.nullable();
			reload     = lv_root->reload;
			if (rootField) dimensions = std::move(rootField->borrowDimensions);
		} else if (indexed) {
			ir_operand = indexed->operand;
			object     = indexed->owner;
			reload     = std::move(indexed->reload);
			dimensions = std::move(indexed->borrowDimensions);
			vs_storage = addressUse == AddressUse::Write || addressUse == AddressUse::Borrow ? ValueStorage::MutableSlot : ValueStorage::ReadOnlySlot;
			b_nullable = bf_body.expressions.at(ie_root->array.get()).types.front().element().nullable();
		} else {
			if (addressUse) return std::nullopt;
			ir_operand = lowerExpression(*e_root);
		}
		const bool                 b_address = vs_storage != ValueStorage::Direct;
		const cloth::ResolvedType &rt_field  = v_path.front().type;
		auto                       project   = [this, path = std::move(v_path), b_address, b_nullable] (LLVMValueRef operand) {
			LLVMValueRef ir_witness = nullptr;
			bool         nullable   = b_nullable;
			for (const FieldStep &fs_step : std::views::reverse(path)) {
				// A presence proof exposes the payload inside the nullable receiver's storage.
				if (nullable) operand = b_address ? nullable::payloadAddress(ir_builder, fs_step.storage, operand) : nullable::payload(ir_builder, operand);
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
		if (reload) result.reload = [project = std::move(project), reload = std::move(reload)] { return project(reload().operand); };
		return SelectedField{ .value = std::move(result), .borrowDimensions = std::move(dimensions) };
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

	std::optional<LoweredValue> FunctionLowering::structPlace (const cloth::Expression &source) {
		const auto &info = bf_body.expressions.at(&source);
		if (info.finalField) return std::nullopt;
		const auto &view = info.types.front();
		// A presence proof can narrow the expression while the place still contains its tag.
		const auto borrow = [&] (LLVMValueRef address, bool nullable, const ObjectAccess &owner) -> LoweredValue {
			if (nullable && !view.nullable()) address = nullable::payloadAddress(ir_builder, mf_functions.valueTypes.get(view), address);
			return { .operand = address, .type = view, .storage = ValueStorage::MutableSlot, .owner = owner };
		};
		if (const auto *local = namedLocal(source)) {
			if (local->storage == ValueStorage::MutableSlot) return borrow(local->operand, local->type.nullable(), local->owner);
		} else if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&source); field && isStoredField(info.symbol)) {
			if (const auto selected = lowerField(*field, AddressUse::Borrow)) {
				const auto &place = selected->value;
				return borrow(place.operand, place.type.nullable(), place.owner);
			}
		} else if (ir_self && dynamic_cast<const cloth::NameExpression *>(&source) && isStoredField(info.symbol)) {
			const auto place = selfField(*info.symbol);
			return borrow(place.operand, place.type.nullable(), place.owner);
		} else if (const auto *index = dynamic_cast<const cloth::IndexExpression *>(&source); index && !info.indexed && isBuiltinOperation(info)) {
			if (const auto address = tryIndexAddress(*index, { .use = AddressUse::Borrow }))
				return borrow(address->operand, bf_body.expressions.at(index->array.get()).types.front().element().nullable(), address->owner);
		}
		return std::nullopt;
	}

	LLVMValueRef FunctionLowering::storeInEntrySlot (LLVMValueRef value) const {
		const LLVMValueRef ir_slot = allocateEntrySlot(ir_builder, LLVMTypeOf(value));
		LLVMBuildStore(ir_builder, value, ir_slot);
		return ir_slot;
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
		if (type == cloth::ResolvedType(cloth::KString) && LLVMIsConstant(value)) return value;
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

	LLVMValueRef FunctionLowering::adoptText (LLVMValueRef value) {
		const cloth::ResolvedType text(cloth::KString);
		return adoptResults(value, { &text, 1 });
	}
}
