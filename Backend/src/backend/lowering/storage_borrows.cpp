// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/function_abi.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/target_layout.hpp>
#include <token/token.hpp>

namespace backend::detail {
		namespace {

				using Code = cde::DiagnosticCode;

				LLVMTypeRef arrayBorrowType (LLVMModuleRef module) {
						const LLVMContextRef context  = LLVMGetModuleContext(module);
						LLVMTypeRef          fields[] = { LLVMIntPtrTypeInContext(context, LLVMGetModuleDataLayout(module)), LLVMInt64TypeInContext(context) };
						return LLVMStructTypeInContext(context, fields, 2, false);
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
				// A capture evaluated once per invocation has its own entry slot. Repeated captures can leave several cells borrowed at once.
				const AddressUse use     = b_siteMayRepeat && mf_functions.borrows.type && info.storage && info.storage->target.aggregateRoot ?
				                               AddressUse::RepeatedFixedBorrow :
				                               AddressUse::StorageBorrow;
				const auto       address = [&] (const LoweredValue &slot, std::span<const ArrayDimension> dimensions = {}) {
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
						if (const auto cell = tryIndexAddress(*index, { .use = use }))
								return address({ .operand = cell->operand, .type = info.types.front(), .storage = ValueStorage::MutableSlot, .owner = cell->owner },
								               cell->borrowDimensions);
				} else if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&source)) {
						if (const auto selected = lowerField(*field, use)) return address(selected->value, selected->borrowDimensions);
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

		const LoweredValue &FunctionLowering::bindReference (const cloth::Token &name, LLVMValueRef address, bool writable) {
				m_locals.erase(&name);
				const LoweredValue &slot = m_locals.emplace(&name, borrowedSlot(address, bf_body.localTypes.at(&name), writable)).first->second;
				checkOwner(slot.owner);
				return slot;
		}

}
