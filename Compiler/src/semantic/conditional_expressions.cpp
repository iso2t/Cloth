// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/ControlFlow.rst

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/storage_path.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	namespace {
		void joinBranchBorrow (PointerBorrow &joined, const PointerBorrow &incoming, StorageRegion scope, const TokenSpan &span) {
			if (incoming.absent()) return;
			if (joined.absent()) {
				joined = incoming;
				return;
			}
			if (joined.regions.size() != incoming.regions.size() || !std::equal(joined.regions.begin(), joined.regions.end() - 1, incoming.regions.begin()))
				fail(Code::PointerLifetime, span, "The branches borrow pointer slots with different lifetimes");
			// Both addresses survive the branch. Distinct outer targets can still be used within their common scope.
			if (joined.regions.back() != incoming.regions.back()) joined.regions.back() = scope;
			joined.target = joined.target.commonWith(incoming.target);
		}
	}

	struct BodyChecker::ConditionalResult {
		const BodyChecker  &checker;
		const ResultTypes  *expected;
		const ResolvedType *broadcast;

		std::optional<ResultTypes>               commonTypes  = {};
		std::optional<Narrowing>                 continuation = {};
		ResultTypes                              shapes       = {};
		std::vector<std::optional<ResolvedType>> represented  = {};
		PointerBorrow                            borrow       = {};
		std::shared_ptr<const std::string>       knownText    = {};

		[[nodiscard]] const ResolvedType *targetForSlot (std::size_t slot, std::size_t arity) const {
			if (arity == 1 && broadcast) return broadcast;
			return expected && slot < expected->size() ? &(*expected)[slot] : nullptr;
		}

		void checkArmResult (const ResultTypes &types, const std::vector<StatementPtr> &statements, const TokenSpan &span) {
			if (statements.empty() || !dynamic_cast<const ExpressionStatement *>(statements.back().get()))
				fail(Code::MissingBranchValue, span, "Conditional branch needs a value");
			const TokenSpan tail = statements.back()->getSpan();
			for (std::size_t slot = 0; slot < types.size(); ++slot) {
				const ResolvedType *hint = expected && slot < expected->size() && !(*expected)[slot].name.empty() ? &(*expected)[slot] : broadcast;
				if (!hint || !checker.containsNullability(*hint)) checker.checkInferredBinding(types[slot], tail);
			}
			if (!commonTypes) {
				commonTypes = types;
				return;
			}
			if (types.size() != commonTypes->size()) {
				const Code code = types.size() > 1 || commonTypes->size() > 1 ? Code::BranchResultArity : Code::BranchTypeMismatch;
				fail(code, tail, std::format("Conditional branches produce {} and {} results", commonTypes->size(), types.size()));
			}
			for (std::size_t slot = 0; slot < types.size(); ++slot) {
				ResolvedType &common = (*commonTypes)[slot];
				if (types[slot] == common) continue;
				const ResolvedType *target = targetForSlot(slot, types.size());
				if (target &&
				    (target->nullable() || target->pointerDepth() || target->array() || *target == ResolvedType(KBoolean) || asClass(target->declaration) ||
				     asInterface(target->declaration)) &&
				    checker.analyzer.accepts(*target, common) && checker.analyzer.accepts(*target, types[slot])) {
					common = *target;
				} else {
					fail(Code::BranchTypeMismatch, tail,
					     std::format("Conditional result {} has types {} and {}", slot + 1, common.spelling(), types[slot].spelling()));
				}
			}
		}

		void mergeContinuation (const Narrowing &narrowed, const ExpressionInfo &value, const TokenSpan &span) {
			const bool first = !continuation;
			join(continuation, narrowed);
			joinBranchBorrow(borrow, value.borrow, { .depth = checker.scopes.size() }, span);
			const ResultTypes &armShapes = value.arrayShapes.empty() ? value.types : value.arrayShapes;
			if (first) {
				knownText = value.knownText;
				shapes    = armShapes;
				represented.reserve(value.types.size());
				for (std::size_t slot = 0; slot < value.types.size(); ++slot) represented.push_back(value.representedAt(slot));
				return;
			}
			if (knownText && (!value.knownText || *knownText != *value.knownText)) knownText.reset();
			if (represented.size() == value.types.size()) {
				for (std::size_t slot = 0; slot < represented.size(); ++slot)
					if (represented[slot] != value.representedAt(slot)) represented[slot].reset();
			}
			if (shapes.size() == armShapes.size()) {
				for (std::size_t slot = 0; slot < shapes.size(); ++slot) shapes[slot] = commonShape(shapes[slot], armShapes[slot]);
			}
		}

		ExpressionInfo finish () {
			ExpressionInfo result{ .types = std::move(commonTypes).value_or(ResultTypes{}), .knownText = std::move(knownText) };
			if (std::ranges::any_of(shapes, hasArrayShape)) result.arrayShapes = std::move(shapes);
			if (result.types.size() == 1 && result.types.front().borrowDepth()) {
				// A branch-local alias may name a cell that outlives the branch. Only the enclosing storage remains visible here.
				if (borrow.target.slot && !checker.storageBinding(borrow.target.slot)) borrow.target.slot = nullptr;
				borrow.regions.resize(result.types.front().borrowDepth());
				result.borrow = std::move(borrow);
			}
			// Box on the selected arm while its binding and constraint are still known.
			for (std::size_t slot = 0; slot < result.types.size(); ++slot) {
				const ResolvedType *target = targetForSlot(slot, result.types.size());
				if (!target) continue;
				ResolvedType      &common = result.types[slot];
				const ResolvedType scalar = common.nullable() ? common.element() : common;
				if ((scalar.integer() || scalar.floating()) && checker.analyzer.program.isNumber(target->nullable() ? target->element() : *target) &&
				    checker.analyzer.accepts(*target, common))
					common = *target;
			}
			if (checker.record && std::ranges::any_of(represented, &std::optional<ResolvedType>::has_value)) {
				if (represented.size() == 1)
					result.representedType = std::move(represented.front());
				else
					result.representedResults = std::move(represented);
			}
			return result;
		}
	};

	ExpressionInfo BodyChecker::condition (const IfExpression &node, const ResultTypes *expected, const bool discard, FloatContext floats,
	                                       const ResolvedType *broadcast, bool allowPointer) {
		ConditionalResult result{ .checker = *this, .expected = expected, .broadcast = broadcast };
		Exits             exits;
		const auto        checkArm = [&] (const std::vector<StatementPtr> &statements, const TokenSpan &span, bool reachable) {
			BodyChecker arm   = *this;
			arm.fs_flow.exits = {};
			if (!reachable) arm.we_capture = nullptr;
			const auto *tail = heapReturnExpression == &node && !statements.empty() ? dynamic_cast<const ExpressionStatement *>(statements.back().get()) :
			                                                                          nullptr;
			if (tail) arm.heapReturnExpression = arm.heapDestination = tail->expression.get();
			const ExpressionInfo value = arm.block(statements, expected, !discard, floats, broadcast, allowPointer);
			if (tail && value.fallsThrough) arm.checkHeapReturn(*tail->expression, value);
			if (reachable) {
				mergeExits(exits, arm.fs_flow.exits);
				if (value.fallsThrough) result.mergeContinuation(arm.fs_flow.narrowed, value, span);
			}
			// Even a statically unreachable arm must produce a compatible value if it falls through.
			if (value.fallsThrough && !discard) result.checkArmResult(value.types, statements, span);
		};

		bool remaining = true;
		for (const auto &[condition, statements, span] : node.branches) {
			BodyChecker guard   = *this;
			guard.fs_flow.exits = {};
			if (!remaining) guard.we_capture = nullptr;
			const auto [yes, no] = guard.test(*condition);
			if (remaining) mergeExits(exits, guard.fs_flow.exits);
			fs_flow.narrowed = yes.facts;
			checkArm(statements, span, remaining && yes.reachable);
			fs_flow.narrowed = no.facts;
			remaining &= no.reachable;
		}
		if (node.otherwise) {
			checkArm(node.otherwise->statements, node.otherwise->span, remaining);
		} else if (!discard && (remaining || result.continuation)) {
			fail(Code::MissingElse, node.getSpan(), std::format("A conditional value requires {}", toString(KElse)));
		} else if (remaining) {
			join(result.continuation, fs_flow.narrowed);
		}
		mergeExits(fs_flow.exits, exits);
		if (!result.continuation) return ExpressionInfo::never();
		fs_flow.narrowed = std::move(*result.continuation);
		return result.finish();
	}
}
