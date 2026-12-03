// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/Bindings.rst

#include <algorithm>
#include <cstddef>
#include <ranges>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>

namespace cloth::semantic {

void WriteEffects::include (const WriteEffects &other) {
	places.insert(other.places.begin(), other.places.end());
	receivers.insert(other.receivers.begin(), other.receivers.end());
	borrows.insert(other.borrows.begin(), other.borrows.end());
	sharedFields |= other.sharedFields;
}

void BodyChecker::noteBorrowedName (const Expression &source) {
	if (const auto *name = dynamic_cast<const NameExpression *>(&source))
		if (const Binding *binding = local(name->name.getNameKey())) analyzer.borrowedLocals.insert(binding->name);
}

const Binding *BodyChecker::storageBinding (const Token *root) const {
	if (!root) return nullptr;
	for (const auto &scope : std::views::reverse(scopes)) {
		const auto found = scope.find(root->getNameKey());
		if (found != scope.end() && found->second.name == root) return &found->second;
	}
	return nullptr;
}

const Token *BodyChecker::knownPointerTarget (StoragePlace place) const {
	place.fact       = PlaceFact::PointerTarget;
	const auto found = fs_flow.narrowed.find(place);
	return found == fs_flow.narrowed.end() ? nullptr : found->second.pointerTarget;
}

void BodyChecker::recordPointerTarget (StoragePlace place, const ResolvedType &type, const Token *target) {
	if (!target) return;
	place.fact = PlaceFact::PointerTarget;
	fs_flow.narrowed.insert_or_assign(place, FlowFact{ .type = type, .pointerTarget = target });
}

void BodyChecker::collectBorrowWrite (WriteEffects &writes, const ResolvedType &type, const Token *root) const {
	// A pointer store can redirect a later dereference. Only a nullable scalar store can change a scalar presence tag.
	if (!type.pointerDepth() && !(type.nullable() && type.addressableScalar())) return;
	const Binding *binding = storageBinding(root);
	writes.borrows.insert({ .type = type, .root = binding && binding->unknownStorage ? nullptr : root });
}

bool BodyChecker::collectArgumentWrites (WriteEffects &writes, ResolvedType parameter, bool mutableParameter, const Token *root) const {
	// The first address was captured at argument evaluation. The callee follows every later pointer slot after all arguments have run.
	bool mayWrite = parameter.reference() && mutableParameter;
	if (parameter.reference()) {
		parameter = parameter.element();
		if (mutableParameter) collectBorrowWrite(writes, parameter, root);
		root = root ? knownPointerTarget({ .root = root }) : nullptr;
	}
	while (parameter.pointerDepth()) {
		if (parameter.nullable()) parameter = parameter.element();
		const bool writable = !parameter.readOnlyPointer();
		parameter = parameter.element();
		if (writable) collectBorrowWrite(writes, parameter, root);
		mayWrite |= writable;
		root = root ? knownPointerTarget({ .root = root }) : nullptr;
	}
	return mayWrite;
}

bool BodyChecker::borrowMayChange (const BorrowWrite &write, const StoragePlace &proof) const {
	if (!proof.path.empty() || (proof.fact != PlaceFact::Presence && proof.fact != PlaceFact::PointerTarget)) return false;
	const Binding *binding = storageBinding(proof.root);
	if (!binding || !binding->type) return false;
	// A proof about **p also depends on the pointer slots used to reach it.
	ResolvedType type = *binding->type;
	for (std::size_t depth = 0;; ++depth) {
		if (type == write.type) {
			if (depth || binding->unknownStorage) return !write.root || analyzer.borrowedLocals.contains(write.root);
			return write.root ? write.root == proof.root : binding->mutableBinding && analyzer.borrowedLocals.contains(proof.root);
		}
		if (depth == proof.dereferences) return false;
		if (type.nullable()) type = type.element();
		if (!type.pointer()) return false;
		type = type.element();
	}
}

bool BodyChecker::writesPlace (const WriteEffects &writes, const StoragePlace &place) const {
	return std::ranges::any_of(writes.places, [&] (const StoragePlace &write) { return write.covers(place); }) ||
	       std::ranges::any_of(writes.receivers, [&] (const StoragePlace &write) { return write.covers(place, true); }) ||
	       std::ranges::any_of(writes.borrows, [&] (const BorrowWrite &write) { return borrowMayChange(write, place); });
}

void BodyChecker::invalidateBorrows (const WriteEffects &writes) {
	if (writes.borrows.empty()) return;
	if (we_capture) we_capture->borrows.insert(writes.borrows.begin(), writes.borrows.end());
	std::erase_if(fs_flow.narrowed, [&] (const Narrowing::value_type &entry) {
		return std::ranges::any_of(writes.borrows, [&] (const BorrowWrite &write) { return borrowMayChange(write, entry.first); });
	});
}

void BodyChecker::writeBorrowedSlot (const ResolvedType &type, const Token *root) {
	WriteEffects writes;
	collectBorrowWrite(writes, type, root);
	invalidateBorrows(writes);
}

}
