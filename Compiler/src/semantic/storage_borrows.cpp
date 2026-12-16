// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/Bindings.rst

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <variant>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/storage_path.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	namespace {
		bool inlineAggregatePath (std::span<const PlaceSegment> path) {
			return std::ranges::all_of(path, [] (const PlaceSegment &segment) {
				const auto *field = std::get_if<const Symbol *>(&segment);
				return !field || std::holds_alternative<const StructFieldDeclaration *>((*field)->declaration);
			});
		}

	}

	void WriteEffects::include (const WriteEffects &other) {
		places.insert(other.places.begin(), other.places.end());
		receivers.insert(other.receivers.begin(), other.receivers.end());
		borrows.insert(other.borrows.begin(), other.borrows.end());
		sharedFields |= other.sharedFields;
		writesBorrowedFields |= other.writesBorrowedFields;
	}

	void BodyChecker::noteBorrowedName (const Expression &source) {
		if (const auto *name = dynamic_cast<const NameExpression *>(&source))
			if (const Binding *binding = local(name->name.getNameKey())) analyzer.borrowedLocals.insert(binding->valueRoot());
	}

	void BodyChecker::recordBorrow (const AddressableStorage &storage, bool writable) {
		if (storage.target.aggregateRoot) analyzer.borrowedLocals.insert(storage.target.aggregateRoot);
		if (!record) return;
		analyzer.program.borrowsObjectFields |= storage.objectField;
		analyzer.program.borrowsArrayElements |= storage.growableElement;
		if (storage.backingLocal) {
			bf_facts.referencedLocals.insert(storage.backingLocal);
			analyzer.program.borrowsObjectFields |= bf_facts.heapOwners.contains(storage.backingLocal);
			if (writable && bf_facts.bindingConstraints.contains(storage.backingLocal)) analyzer.program.borrowsConstrainedLocals = true;
		}
		const auto &type = storage.type;
		if (writable && storage.target.slot && (type.nullable() || type.classReference() || type.pointerDepth()))
			bf_facts.aliasedAddressSlots.insert(storage.target.slot);
	}

	void BodyChecker::fieldStorage (ExpressionInfo &field, const Receiver *receiver) const {
		const auto &type        = field.types.front();
		const bool  structField = std::holds_alternative<const StructFieldDeclaration *>(field.symbol->declaration);
		if (!structField && !field.symbol->classFieldIndex) {
			if (std::holds_alternative<const EnumFieldDeclaration *>(field.symbol->declaration)) field.finalField = field.symbol;
			return;
		}
		if (const auto *parameter = std::get_if<const ClassParameterDeclaration *>(&field.symbol->declaration);
		    parameter && !(*parameter)->parameter.isMutable())
			field.finalField = field.symbol;
		else if (structField && receiver)
			field.finalField = receiver->finalField;
		const auto *parent = structField && receiver && receiver->storage ? &*receiver->storage : nullptr;
		// A struct projection needs an actual inline slot. A getter result and a narrowed nullable struct have no stable subobject to lend.
		if (structField && receiver && (!parent || parent->type.nullable())) return;
		const bool inlineLocal = parent && parent->backingLocal && !parent->objectField && !parent->growableElement;
		if (!type.addressableScalar() && !(type.suffixes.empty() && asStruct(type.declaration))) {
			const bool fixedCells    = inlineLocal && type.arrayExtent() && type.element().addressableScalar();
			const bool indexedParent = inlineLocal && std::ranges::any_of(parent->target.path, isIndexSegment);
			if (!fixedCells && (!type.borrowableGrowableArray() || indexedParent)) return;
		}
		const bool protectedSelf =
		    (rp_receiverPhase == ReceiverPhase::FieldInitializer && field.receiverFieldPath != ReceiverFieldPath::None) ||
		    (field.receiverFieldPath == ReceiverFieldPath::Stored && context.kind == SymbolKind::Operator && context.name.getOperator() == OIndexValidate);
		field.storage = AddressableStorage{ .type            = type,
		                                    .region          = parent ? parent->region : StorageRegion{ .depth = scopes.size() },
		                                    .writable        = !field.finalField && !protectedSelf && (!parent || parent->writable),
		                                    .backingLocal    = parent ? parent->backingLocal : nullptr,
		                                    .objectField     = !parent || parent->objectField,
		                                    .growableElement = parent && parent->growableElement };
		// A field of a tracked growable cell shares the cell's index and runtime validity check.
		if (inlineLocal || (parent && parent->target.aggregateRoot)) {
			field.storage->target = { .aggregateRoot = parent->backingLocal, .path = parent->target.path };
			field.storage->target.path.emplace_back(field.symbol);
		}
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
		if (borrow.target.slot || borrow.target.aggregateRoot) {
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

	void BodyChecker::collectBorrowWrite (WriteEffects &writes, const ResolvedType &type, const BorrowTarget &target) const {
		const bool numeric = type.integer() || type.floating();
		if (!numeric && !type.pointerDepth() && !type.classReference() && !(type.nullable() && type.addressableScalar())) return;
		const Binding *binding = storageBinding(target.slot);
		if (numeric && binding && !binding->unknownStorage && !binding->constrained) return;
		writes.borrows.insert({ .type = type, .target = binding && binding->unknownStorage ? binding->alias : target });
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
			parameter           = parameter.element();
			if (writable) collectBorrowWrite(writes, parameter, target);
			mayWrite |= writable;
			target = target.slot ? knownPointerTarget({ .root = target.slot }) : BorrowTarget{};
		}
		return mayWrite;
	}

	bool BodyChecker::borrowMayChange (const BorrowWrite &write, const StoragePlace &proof) const {
		if (write.type.integer() || write.type.floating()) {
			if (proof.fact != PlaceFact::ConstrainedValue) return false;
		} else if (proof.fact != PlaceFact::Presence && proof.fact != PlaceFact::GuardedPresence && proof.fact != PlaceFact::PointerTarget &&
		           proof.fact != PlaceFact::PointerRegion)
			return false;
		if (write.target.aggregateRoot) {
			const BorrowTarget target = aggregateTarget(proof);
			if (target.aggregateRoot) {
				// A cell write cannot clear its containing array. A merged pointer target can name only a common prefix.
				if (!proof.path.empty() && write.target.path.size() > proof.path.size()) return false;
				return heapSlotsMayAlias(target.aggregateRoot, write.target.aggregateRoot) && overlappingPaths(write.target.path, target.path);
			}
		}
		const Token   *root    = write.target.slot;
		const Binding *binding = storageBinding(proof.root);
		if (!proof.path.empty()) return !root || heapSlotsMayAlias(root, proof.root) || proof.dereferences || (binding && binding->unknownStorage);
		if (!binding || !binding->type) return false;
		// A proof about **p also depends on the pointer slots used to reach it.
		ResolvedType type = *binding->type;
		for (std::size_t depth = 0;; ++depth) {
			if (type == write.type) {
				if (depth || binding->unknownStorage) return !root || analyzer.borrowedLocals.contains(root);
				if (root) return heapSlotsMayAlias(root, proof.root);
				const bool writable = binding->mutableBinding || binding->heapAllocation || !binding->heapSources.empty() ||
				                      bf_facts.aliasedAddressSlots.contains(proof.root);
				return writable && analyzer.borrowedLocals.contains(proof.root);
			}
			if (depth == proof.dereferences) return false;
			if (type.nullable()) type = type.element();
			if (!type.pointer()) return false;
			type = type.element();
		}
	}

	bool BodyChecker::receiverMayChange (const ReceiverWrite &write, const StoragePlace &proof) const {
		if (replacesBorrowedStorage(write.place, proof)) return true;
		if (!write.place.covers(proof, true)) return false;
		if (!write.firstIndex || proof.path.size() == write.place.path.size()) return true;
		// Only the first index below this receiver moves, even when the proof is for a nested field or row.
		const auto *index = std::get_if<IntegerValue>(&proof.path[write.place.path.size()]);
		return !index || compareIntegers({ .magnitude = *index }, { .magnitude = *write.firstIndex }) >= 0;
	}

	bool BodyChecker::writesPlace (const WriteEffects &writes, const StoragePlace &place) const {
		const bool shared = sharedPlace(place);
		return (writes.sharedFields && shared) || (writes.writesBorrowedFields && couldBorrowField(place)) ||
		       std::ranges::any_of(writes.places,
		                           [&] (const StoragePlace &write) {
			                           if (write.fact != PlaceFact::Presence) return write == place;
			                           return write.covers(place) || replacesBorrowedStorage(write, place) || (shared && sharedPlace(write));
		                           }) ||
		       std::ranges::any_of(writes.receivers,
		                           [&] (const ReceiverWrite &write) { return receiverMayChange(write, place) || (shared && sharedPlace(write.place)); }) ||
		       std::ranges::any_of(writes.borrows, [&] (const BorrowWrite &write) { return borrowMayChange(write, place); });
	}

	BorrowTarget BodyChecker::aggregateTarget (const StoragePlace &place) const {
		if (place.dereferences && place.path.empty()) return knownPointerTarget({ .root = place.root, .dereferences = place.dereferences - 1 });
		const Binding *root = storageBinding(place.root);
		if (!root) return {};
		if (place.path.empty()) return root->alias;
		if (root->type &&
		    (root->type->borrowableFixedArray() || root->type->borrowableGrowableArray() ||
		     (root->type->suffixes.empty() && asStruct(root->type->declaration))) &&
		    inlineAggregatePath(place.path))
			return { .aggregateRoot = root->name, .path = place.path };
		return {};
	}

	bool BodyChecker::heapSlotsMayAlias (const Token *left, const Token *right) const {
		if (left == right) return true;
		const auto *a = storageBinding(left), *b = storageBinding(right);
		if (!a || !b) return false;
		return a->heapSources.contains(right) || b->heapSources.contains(left) ||
		       std::ranges::any_of(a->heapSources, [&] (const Token *source) { return b->heapSources.contains(source); });
	}

	bool BodyChecker::replacesBorrowedStorage (const StoragePlace &write, const StoragePlace &proof) const {
		if (write.root != proof.root && heapSlotsMayAlias(write.root, proof.root)) {
			StoragePlace alias = write;
			alias.root         = proof.root;
			if (alias.covers(proof)) return true;
		}
		if (proof.path.empty()) {
			const BorrowTarget target = aggregateTarget(proof);
			if (target.aggregateRoot)
				return heapSlotsMayAlias(write.root, target.aggregateRoot) && inlineAggregatePath(write.path) && overlappingPaths(write.path, target.path);
		}
		if (!couldBorrowField(proof)) return false;
		const Binding *root = storageBinding(write.root);
		// A pointer whose targets differ across branches may still refer to a cell of this array.
		if (root && root->type && root->type->borrowableFixedArray() && inlineAggregatePath(write.path)) {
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
		return type.addressableScalar() && !aggregateTarget(place).aggregateRoot;
	}

	void BodyChecker::invalidateBorrows (const WriteEffects &writes) {
		if (writes.borrows.empty()) return;
		if (we_capture) we_capture->borrows.insert(writes.borrows.begin(), writes.borrows.end());
		std::erase_if(fs_flow.narrowed, [&] (const Narrowing::value_type &entry) {
			return std::ranges::any_of(writes.borrows, [&] (const BorrowWrite &write) { return borrowMayChange(write, entry.first); });
		});
	}

	void BodyChecker::writeBorrowedSlot (const ResolvedType &type, const BorrowTarget &target) {
		WriteEffects writes;
		collectBorrowWrite(writes, type, target);
		invalidateBorrows(writes);
	}
}
