// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/Bindings.rst

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <variant>

#include <ast/decl/declarations.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {

void WriteEffects::include (const WriteEffects &other) {
	places.insert(other.places.begin(), other.places.end());
	receivers.insert(other.receivers.begin(), other.receivers.end());
	borrows.insert(other.borrows.begin(), other.borrows.end());
	sharedFields |= other.sharedFields;
	writesBorrowedFields |= other.writesBorrowedFields;
}

void BodyChecker::noteBorrowedName (const Expression &source) {
	if (const auto *name = dynamic_cast<const NameExpression *>(&source))
		if (const Binding *binding = local(name->name.getNameKey())) analyzer.borrowedLocals.insert(binding->name);
}

void BodyChecker::recordBorrow (const AddressableStorage &storage, bool writable) {
	if (storage.target.fixedArray) analyzer.borrowedLocals.insert(storage.target.fixedArray);
	if (!record) return;
	analyzer.program.borrowsObjectFields |= storage.objectField;
	analyzer.program.borrowsArrayElements |= storage.growableElement;
	if (storage.backingLocal) {
		bf_facts.referencedLocals.insert(storage.backingLocal);
		if (writable && bf_facts.bindingConstraints.contains(storage.backingLocal)) analyzer.program.borrowsConstrainedLocals = true;
	}
	const auto &type = storage.type;
	if (writable && storage.target.slot && ((type.nullable() ? type.element() : type).classReference() || type.pointerDepth()))
		bf_facts.aliasedAddressSlots.insert(storage.target.slot);
}

void BodyChecker::fieldStorage (ExpressionInfo &field, const AddressableStorage *base, bool implicit) const {
	const auto &type = field.types.front();
	if (!type.addressableScalar() && !type.borrowableGrowableArray() && !(type.suffixes.empty() && asStruct(type.declaration))) return;
	const bool structField = std::holds_alternative<const StructFieldDeclaration *>(field.symbol->declaration);
	if (!structField && !field.symbol->classFieldIndex) return;
	// A struct projection needs an actual inline slot. A getter result and a narrowed nullable struct have no stable subobject to lend.
	if (structField && !implicit && (!base || base->type.nullable())) return;
	const bool protectedSelf =
	        (rp_receiverPhase == ReceiverPhase::FieldInitializer && field.receiverFieldPath != ReceiverFieldPath::None) ||
	        (field.receiverFieldPath == ReceiverFieldPath::Stored && context.kind == SymbolKind::Operator && context.name.getOperator() == OIndexValidate);
	const auto *parent = structField ? base : nullptr;
	field.storage      = AddressableStorage{ .type            = type,
		                                 .region          = parent ? parent->region : StorageRegion{ .depth = scopes.size() },
		                                 .writable        = !protectedSelf && (!parent || parent->writable),
		                                 .backingLocal    = parent ? parent->backingLocal : nullptr,
		                                 .objectField     = !parent || parent->objectField,
		                                 .growableElement = parent && parent->growableElement };
}

const Binding *BodyChecker::storageBinding (const Token *root) const {
	if (!root) return nullptr;
	for (const auto &scope : std::views::reverse(scopes)) {
		const auto found = scope.find(root->getNameKey());
		if (found != scope.end() && found->second.name == root) return &found->second;
	}
	return nullptr;
}

BorrowTarget BodyChecker::knownPointerTarget (StoragePlace place) const {
	place.fact       = PlaceFact::PointerTarget;
	const auto found = fs_flow.narrowed.find(place);
	return found == fs_flow.narrowed.end() ? BorrowTarget{} : found->second.pointerTarget;
}

void BodyChecker::recordPointerValue (StoragePlace place, const ResolvedType &type, const PointerBorrow &borrow) {
	if (!type.pointerDepth()) return;
	place.fact = PlaceFact::PointerRegion;
	fs_flow.narrowed.insert_or_assign(place, FlowFact{ .type = type, .pointerRegion = borrow.regions.empty() ? StorageRegion{} : borrow.regions.back() });
	if (borrow.target.slot || borrow.target.fixedArray) {
		place.fact = PlaceFact::PointerTarget;
		fs_flow.narrowed.insert_or_assign(place, FlowFact{ .type = type, .pointerTarget = borrow.target });
	}
}

std::optional<std::size_t> BodyChecker::borrowSource (const ExpressionInfo &value, const ResolvedType &type, const TokenSpan &use) const {
	if (value.types.front() == ResolvedType(KNull)) return {};
	const auto &regions = value.borrow.regions;
	if (regions.size() == type.borrowDepth()) {
		if (regions.back().absent()) return {};
		const Token *source = regions.back().parameter;
		const auto  &params = callable(context)->parameters;
		const auto   param  = std::ranges::find_if(params, [source] (const ParameterDeclaration &p) { return &p.name == source; });
		if (param != params.end()) {
			for (std::size_t layer = 0; layer < regions.size(); ++layer)
				if (regions[layer] != StorageRegion{ .depth = layer, .parameter = source })
					fail(Code::PointerLifetime, use, "Every returned pointer layer must come from the same caller borrow", source);
			return static_cast<std::size_t>(param - params.begin());
		}
	}
	fail(Code::PointerLifetime, use, "This address must come from the same caller pointer or reference parameter on every path", &context.name);
}

void BodyChecker::collectBorrowWrite (WriteEffects &writes, const ResolvedType &type, BorrowTarget target) const {
	const bool numeric = type.integer() || type.floating();
	if (!numeric && !type.pointerDepth() && !type.classReference() && !(type.nullable() && type.addressableScalar())) return;
	const Binding *binding = storageBinding(target.slot);
	if (numeric && binding && !binding->unknownStorage && !binding->constrained) return;
	if (binding && binding->unknownStorage) {
		target.slot       = nullptr;
		target.fixedArray = binding->alias.fixedArray;
	}
	writes.borrows.insert({ .type = type, .target = target });
}

bool BodyChecker::collectArgumentWrites (WriteEffects &writes, ResolvedType parameter, bool mutableParameter, BorrowTarget target) const {
	// The first address was captured at argument evaluation. The callee follows every later pointer slot after all arguments have run.
	bool mayWrite = parameter.reference() && mutableParameter;
	if (parameter.reference()) {
		parameter = parameter.element();
		if (mutableParameter) collectBorrowWrite(writes, parameter, target);
		target = target.slot ? knownPointerTarget({ .root = target.slot }) : BorrowTarget{};
	}
	while (parameter.pointerDepth()) {
		if (parameter.nullable()) parameter = parameter.element();
		const bool writable = !parameter.readOnlyPointer();
		parameter = parameter.element();
		if (writable) collectBorrowWrite(writes, parameter, target);
		mayWrite |= writable;
		target = target.slot ? knownPointerTarget({ .root = target.slot }) : BorrowTarget{};
	}
	return mayWrite;
}

bool BodyChecker::borrowMayChange (const BorrowWrite &write, const StoragePlace &proof) const {
	if (write.type.integer() || write.type.floating()) {
		if (proof.fact != PlaceFact::ConstrainedValue) return false;
	} else if (proof.fact != PlaceFact::Presence && proof.fact != PlaceFact::PointerTarget && proof.fact != PlaceFact::PointerRegion)
		return false;
	if (write.target.fixedArray) {
		const Token *array = containingFixedArray(proof);
		if (array && array != write.target.fixedArray) return false;
	}
	const Token   *root    = write.target.slot;
	const Binding *binding = storageBinding(proof.root);
	if (!proof.path.empty()) return !root || root == proof.root || proof.dereferences || (binding && binding->unknownStorage);
	if (!binding || !binding->type) return false;
	// A proof about **p also depends on the pointer slots used to reach it.
	ResolvedType type = *binding->type;
	for (std::size_t depth = 0;; ++depth) {
		if (type == write.type) {
			if (depth || binding->unknownStorage) return !root || analyzer.borrowedLocals.contains(root);
			return root ? root == proof.root : binding->mutableBinding && analyzer.borrowedLocals.contains(proof.root);
		}
		if (depth == proof.dereferences) return false;
		if (type.nullable()) type = type.element();
		if (!type.pointer()) return false;
		type = type.element();
	}
}

bool BodyChecker::writesPlace (const WriteEffects &writes, const StoragePlace &place) const {
	const auto overlaps = [&] (const StoragePlace &write, bool descendants) {
		return write.covers(place, descendants) || replacesBorrowedStorage(write, place);
	};
	return (writes.sharedFields && sharedPlace(place)) || (writes.writesBorrowedFields && couldBorrowField(place)) ||
	       std::ranges::any_of(writes.places, [&] (const StoragePlace &write) { return overlaps(write, false); }) ||
	       std::ranges::any_of(writes.receivers, [&] (const StoragePlace &write) { return overlaps(write, true); }) ||
	       std::ranges::any_of(writes.borrows, [&] (const BorrowWrite &write) { return borrowMayChange(write, place); });
}

const Token *BodyChecker::containingFixedArray (const StoragePlace &place) const {
	if (place.dereferences && place.path.empty()) return knownPointerTarget({ .root = place.root, .dereferences = place.dereferences - 1 }).fixedArray;
	const Binding *root = storageBinding(place.root);
	if (!root) return nullptr;
	if (place.path.empty()) return root->alias.fixedArray;
	return place.path.size() == 1 && root->type && root->type->borrowableFixedArray() ? root->name : nullptr;
}

bool BodyChecker::replacesBorrowedStorage (const StoragePlace &write, const StoragePlace &proof) const {
	if (const Token *array = containingFixedArray(proof)) return write.root == array && write.path.size() <= 1;
	if (!couldBorrowField(proof)) return false;
	const Binding *root = storageBinding(write.root);
	// A pointer whose targets differ across branches may still refer to a cell of this array.
	if (root && root->type && root->type->borrowableFixedArray() && write.path.size() <= 1) {
		const Binding *borrower = storageBinding(proof.root);
		return borrower && !borrower->storageRegion.parameter && analyzer.borrowedLocals.contains(root->name);
	}
	return !write.path.empty() || (root && root->type && asStruct(root->type->declaration) && !root->type->pointerDepth());
}

bool BodyChecker::couldBorrowField (const StoragePlace &place) const {
	const auto *binding = storageBinding(place.root);
	if (!binding || !binding->type || (!binding->unknownStorage && !place.dereferences)) return false;
	ResolvedType type = *binding->type;
	for (std::size_t depth = 0; depth < place.dereferences; ++depth) {
		if (type.nullable()) type = type.element();
		if (!type.pointer()) return false;
		type = type.element();
	}
	// Pointer-valued slots can only live in a function frame.
	return type.addressableScalar() && !containingFixedArray(place);
}

void BodyChecker::invalidateBorrows (const WriteEffects &writes) {
	if (writes.borrows.empty()) return;
	if (we_capture) we_capture->borrows.insert(writes.borrows.begin(), writes.borrows.end());
	std::erase_if(fs_flow.narrowed, [&] (const Narrowing::value_type &entry) {
		return std::ranges::any_of(writes.borrows, [&] (const BorrowWrite &write) { return borrowMayChange(write, entry.first); });
	});
}

void BodyChecker::writeBorrowedSlot (const ResolvedType &type, BorrowTarget target) {
	WriteEffects writes;
	collectBorrowWrite(writes, type, target);
	invalidateBorrows(writes);
}
}
