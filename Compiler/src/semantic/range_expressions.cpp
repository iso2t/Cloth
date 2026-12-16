// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Operators.rst

#include <exception>
#include <format>
#include <optional>
#include <utility>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <diagnostics.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <token/token.hpp>

namespace cloth::semantic {

	namespace {
		void requireRangeMember (const Expression &member, const ResolvedType &actual, const ResolvedType &endpoint) {
			if (actual != endpoint)
				fail(Code::InvalidRangeMembership, member.getSpan(),
				     std::format("Range membership requires {}, got {}", endpoint.spelling(), actual.spelling()));
		}
	}

	ResolvedType BodyChecker::rangeType (const ResolvedType &endpoint, const TokenSpan &where) const {
		if (!analyzer.program.rangeStruct) fail(Code::UnsupportedType, where, "Numeric ranges require std::Range from std/range.co");
		ResolvedType range = analyzer.ownerType(*analyzer.program.rangeStruct);
		analyzer.applyArguments(range, { endpoint });
		return range;
	}

	std::optional<ResolvedType> BodyChecker::rangeEndpointHint (const BinaryExpression &range, bool *defaulted) const {
		std::optional<ResolvedType> fallback;
		for (const Expression *bound : { range.left.get(), range.right.get() }) {
			if (const auto hint = comparisonHint(*bound, false, &fallback); hint && analyzer.numeric(*hint)) return hint;
		}
		if (defaulted) *defaulted = fallback.has_value();
		return fallback;
	}

	void BodyChecker::checkFiniteRangeBound (const Expression &bound, const ResolvedType &type, Code code) const {
		// Constant initializers check the value only if evaluation reaches this range.
		if (numericCheck == NumericCheck::Deferred) return;
		const ExpressionFacts *facts = record ? &bf_facts.expressions : ef_probeConstants;
		if (!b_inferenceDefaults && facts && type.floating()) requireFinite(bound, *facts, code);
	}

	std::optional<ResolvedType> BodyChecker::checkRangeBounds (const BinaryExpression &node, const ResolvedType *endpoint, Code code) {
		const auto checkBound = [&] (BodyChecker &checker, const Expression &bound, const ResolvedType *expected) {
			const auto type = checker.scalar(bound, expected, FloatContext{ .contextual = true });
			if (!type) return type;
			if (!analyzer.numeric(*type) || (expected && *type != *expected)) fail(code, bound.getSpan(), "Range endpoints require one exact numeric type");
			checker.checkFiniteRangeBound(bound, *type, code);
			return type;
		};
		const auto lower = checkBound(*this, *node.left, endpoint);
		if (!lower) {
			std::optional<BodyChecker> unreachable;
			checkBound(onPath(false, unreachable), *node.right, endpoint);
			return {};
		}
		const ResolvedType &selected = endpoint ? *endpoint : *lower;
		return checkBound(*this, *node.right, &selected);
	}

	ExpressionInfo BodyChecker::rangeValue (const BinaryExpression &node, const ResolvedType *endpoint, Code code) {
		bool       defaulted = false;
		const auto inferred  = endpoint ? std::nullopt : rangeEndpointHint(node, &defaulted);
		const auto selected  = checkRangeBounds(node, inferred ? &*inferred : endpoint, code);
		if (!selected) return ExpressionInfo::never();
		const ResolvedType range = rangeType(*selected, node.op.getSpan());
		analyzer.checkBounds(range, node.op.getSpan(), context);
		if (record) analyzer.useType(range, context, node.op.getSpan());
		return { .types = { range }, .resultUsesTypeDefault = defaulted, .range = RangeOperation::Construct };
	}

	// Captured operands and overloaded range operators can supply a type hint in place of literal bounds.
	const BinaryExpression *BodyChecker::rangeLiteral (const Expression &source, std::optional<ResolvedType> &hint) const {
		for (const CapturedOperand *operand = captured; operand; operand = operand->previous) {
			if (operand->node == &source) {
				if (operand->value.resultKind() == ResultKind::Single) hint = operand->value.types.front();
				return nullptr;
			}
		}
		const auto *bounds = dynamic_cast<const BinaryExpression *>(&source);
		if (!bounds || (bounds->op.getOperator() != ORange && bounds->op.getOperator() != ORangeInclusive)) return nullptr;
		if (analyzer.hasOperator(bounds->op.getNameKey())) {
			BodyChecker probe = makeProbe(nullptr);
			try {
				if (const auto call = probe.binaryOperator(*bounds, nullptr, true, {})) {
					if (call->resultKind() == ResultKind::Single) hint = call->types.front();
					return nullptr;
				}
			} catch (const cde::ClothDiagnostic &) {
				// Resolve the operator with the effects of preceding operands in scope.
				return nullptr;
			}
		}
		return bounds;
	}

	ExpressionInfo BodyChecker::literalRangeMembership (const BinaryExpression &node, const BinaryExpression &bounds, const Expression &member,
	                                                    std::optional<ResolvedType> hint) {
		// The member's fixed type takes precedence over typed bounds and then literal defaults.
		for (const Expression *bound : { bounds.left.get(), bounds.right.get() })
			if (!hint) hint = comparisonHint(*bound);
		for (const Expression *value : { &member, bounds.left.get(), bounds.right.get() })
			if (!hint) hint = comparisonHint(*value, true);
		const ResolvedType endpoint = hint ? std::move(*hint) : ResolvedType(KInteger);
		if (!analyzer.numeric(endpoint)) fail(Code::InvalidRangeMembership, member.getSpan(), "Range membership requires a non-nullable numeric value");

		std::exception_ptr boundError;
		const auto         operand = [&] (BodyChecker &checker, const Expression &source) -> std::optional<ResolvedType> {
			if (&source == &member) return checker.scalar(source, &endpoint, FloatContext{ .contextual = true });
			ExpressionInfo range;
			try {
				range = checker.rangeValue(bounds, &endpoint, Code::InvalidRangeMembership);
			} catch (const cde::ClothDiagnostic &error) {
				if (!contextualFailure(error)) throw;
				// Check in source order, but diagnose the membership value before a mistyped bound.
				boundError = std::current_exception();
				return {};
			}
			if (ExpressionFacts *facts = checker.record ? &checker.bf_facts.expressions : checker.ef_probeConstants) facts->insert_or_assign(&bounds, range);
			return range.fallsThrough ? std::optional{ range.types.front() } : std::nullopt;
		};
		const auto                 left = operand(*this, *node.left);
		std::optional<BodyChecker> unreachable;
		const auto                 right = operand(onPath(left.has_value(), unreachable), *node.right);
		if (boundError) {
			if (const auto &actual = &member == node.left.get() ? left : right) requireRangeMember(member, *actual, endpoint);
			std::rethrow_exception(boundError);
		}
		if (!left || !right) return ExpressionInfo::never();
		return equality(node, *left, *right);
	}

	std::optional<ExpressionInfo> BodyChecker::contextualRangeComparison (const BinaryExpression &node) {
		std::optional<ResolvedType> leftHint, rightHint;
		const BinaryExpression     *leftLiteral = rangeLiteral(*node.left, leftHint), *rightLiteral = rangeLiteral(*node.right, rightHint);
		std::optional<ResolvedType> expectedRange;
		const Expression           *member    = nullptr;
		const auto knownRange = [this] (const std::optional<ResolvedType> &hint) -> const ResolvedType * {
			return hint && analyzer.program.rangeEndpoint(*hint) ? &*hint : nullptr;
		};
		const auto peerRange = [&] (const Expression &peer, const std::optional<ResolvedType> &hint,
		                                                const ResolvedType *range = nullptr) -> std::optional<ResolvedType> {
			if (knownRange(hint)) return hint;
			if (!dynamic_cast<const IfExpression *>(&peer)) return {};
			// A conditional can need a nullable range context before its branches have a common type.
			BodyChecker probe         = makeProbe(nullptr);
			probe.b_inferenceDefaults = true;
			const auto natural        = probe.scalar(peer, range && range->nullable() ? range : nullptr);
			return knownRange(natural) ? natural : std::nullopt;
		};

		if (leftLiteral && rightLiteral) {
			auto endpoint = rangeEndpointHint(*leftLiteral);
			if (!endpoint) endpoint = rangeEndpointHint(*rightLiteral);
			if (endpoint) expectedRange = rangeType(*endpoint, node.op.getSpan());
		} else if (const BinaryExpression *bounds = leftLiteral ? leftLiteral : rightLiteral) {
			const Expression &peer = leftLiteral ? *node.right : *node.left;
			auto              hint = comparisonHint(peer);
			expectedRange          = peerRange(peer, hint);
			if (!expectedRange) return literalRangeMembership(node, *bounds, peer, std::move(hint));
		} else {
			if (dynamic_cast<const NullLiteral *>(node.left.get()) || dynamic_cast<const NullLiteral *>(node.right.get())) return {};
			if (!leftHint && (hasEqualityHint(*node.left) || dynamic_cast<const IfExpression *>(node.left.get()))) leftHint = comparisonHint(*node.left);
			if (!rightHint && (hasEqualityHint(*node.right) || dynamic_cast<const IfExpression *>(node.right.get()))) rightHint = comparisonHint(*node.right);
			const ResolvedType *leftRange = knownRange(leftHint);
			const ResolvedType *range     = leftRange ? leftRange : knownRange(rightHint);
			if (!range) return {};
			expectedRange          = *range;
			const Expression &peer = leftRange ? *node.right : *node.left;
			const auto       &hint = leftRange ? rightHint : leftHint;
			if (const auto other = peerRange(peer, hint ? hint : comparisonHint(peer), range)) {
				if (other->nullable() && !range->nullable()) expectedRange->suffixes.emplace_back(NullableSuffix{});
			} else {
				member = &peer;
			}
		}

		const auto expected = [&] (const Expression &operand) -> const ResolvedType * {
			if (!expectedRange) return nullptr;
			return &operand == member ? analyzer.program.rangeEndpoint(*expectedRange) : &*expectedRange;
		};
		const auto left = scalar(*node.left, expected(*node.left), FloatContext{ .contextual = true });
		if (!expectedRange && left) {
			if (const ResolvedType *endpoint = analyzer.program.rangeEndpoint(*left)) expectedRange = rangeType(*endpoint, node.op.getSpan());
		}
		std::optional<BodyChecker> unreachable;
		const auto                 right = onPath(left.has_value(), unreachable).scalar(*node.right, expected(*node.right), FloatContext{ .contextual = true });
		if (!left || !right) return ExpressionInfo::never();
		return equality(node, *left, *right);
	}

	std::optional<RangeOperation> BodyChecker::rangeComparison (const BinaryExpression &node, const ResolvedType &left, const ResolvedType &right) const {
		const Operator      op           = node.op.getOperator();
		const ResolvedType *leftEndpoint = analyzer.program.rangeEndpoint(left), *rightEndpoint = analyzer.program.rangeEndpoint(right);
		if ((op == OColon || node.op.getLexeme() == toString(KIs)) && (leftEndpoint || !rightEndpoint || left == ResolvedType(KNull)))
			fail(Code::InvalidRangeMembership, node.op.getSpan(),
			     std::format("Operator '{}' requires a numeric value on the left and a range on the right", node.op.getLexeme()));
		const ResolvedType *endpoint = leftEndpoint ? leftEndpoint : rightEndpoint;
		if (op != OIdentity && endpoint && left != ResolvedType(KNull) && right != ResolvedType(KNull)) {
			if (leftEndpoint && rightEndpoint) {
				if (*leftEndpoint != *rightEndpoint) incomparableTypes(node.op, left, right);
				return RangeOperation::Equal;
			}
			const Expression &range = leftEndpoint ? *node.left : *node.right, &member = leftEndpoint ? *node.right : *node.left;
			if ((leftEndpoint ? left : right).nullable()) fail(Code::NullablePayloadAccess, range.getSpan(), "Range membership requires a present range");
			requireRangeMember(member, leftEndpoint ? right : left, *endpoint);
			return RangeOperation::Membership;
		}
		return {};
	}
}
