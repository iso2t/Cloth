// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstddef>
#include <format>
#include <optional>
#include <vector>

#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/storage_path.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {

	void BodyChecker::mergeElementHint (std::optional<ResolvedType> &common, const std::optional<ResolvedType> &next, const TokenSpan &use, const Code code) {
		if (!next) return;
		if (common && *common != *next) {
			const ResolvedType rt_merged = refineShape(*common, *next);
			if (rt_merged != refineShape(*next, *common))
				fail(code, use, std::format("Incompatible element types {} and {}", common->spelling(), next->spelling()));
			common = rt_merged;
		} else
			common = next;
	}

	std::optional<ResolvedType> BodyChecker::arrayElementHint (const ArrayLiteral &literal, FloatContext floats, bool &defaulted) {
		std::optional<ResolvedType> elem, fallback;
		bool                        typed = false;
		for (const auto &part : literal.elements) {
			const auto next = elementHint(*part, floats, &fallback);
			if (next && elementEvidence(*part) == ElementEvidence::Typed) typed = true;
			mergeElementHint(elem, next, part->getSpan(), Code::InvalidArray);
		}
		defaulted = !typed && fallback.has_value();
		return elem ? elem : fallback;
	}

	ExpressionInfo BodyChecker::arrayLiteral (const ArrayLiteral &literal, const ResolvedType *hint, FloatContext floats) {
		std::optional<ResolvedType> elem;
		bool                        defaulted = false;
		if (hint && hint->array()) {
			if (const auto extent = hint->arrayExtent(); extent && *extent != literal.elements.size())
				fail(Code::InvalidArray, literal.getSpan(), "Array literal length does not match " + hint->spelling());
			elem = hint->element();
		}
		if (!elem) {
			elem = makeProbe(ef_probeConstants).arrayElementHint(literal, floats, defaulted);
			if (elem) checkInferredBinding(*elem, literal.getSpan());
		}
		if ((literal.elements.empty() && !elem) || (elem && elem->name == toString(KNull))) {
			fail(Code::InvalidArray, literal.getSpan(), "Array literal needs an element type");
		}
		bool                        b_continues = true;
		std::optional<ResolvedType> shape       = elem;
		std::optional<BodyChecker>  opt_unreachable;
		for (const ExpressionPtr &part : literal.elements) {
			BodyChecker &bc_part = onPath(b_continues, opt_unreachable);
			// Without a fixed peer, each generic call must agree on its own default width.
			const bool useHint = elem && (!defaulted || elementEvidence(*part) != ElementEvidence::Typed);
			const auto actual  = bc_part.scalar(*part, useHint ? &*elem : nullptr, floats);
			b_continues &= actual.has_value();
			if (!actual) continue;
			if (!elem) elem = *actual;
			const TokenSpan span = part->getSpan();
			requireStoredValue(*elem, *actual, span, Code::InvalidArray);
			*elem                        = refineShape(*elem, *actual, &span);
			const ResolvedType partShape = bc_part.shapeOf(*part, *actual);
			shape                        = shape ? refineShape(*shape, partShape, &span) : partShape;
		}
		if (!b_continues || !elem || !shape) return ExpressionInfo::never();
		const ArraySuffix outer{ .extent = literal.elements.size() };
		elem->suffixes.emplace_back(outer);
		shape->suffixes.emplace_back(outer);
		if (record && !elem->dependent()) analyzer.useArrayLiteral(*elem, literal);
		return { .types = { *elem }, .resultUsesTypeDefault = defaulted, .arrayShapes = { *shape } };
	}

	ExpressionInfo BodyChecker::structLiteral (const StructLiteral &literal, const ResolvedType *hint) {
		const StructDeclaration *td = hint && hint->suffixes.empty() ? asStruct(hint->declaration) : nullptr;
		if (!td || td->fields.size() != literal.fields.size()) {
			fail(Code::InvalidStructLiteral, literal.getSpan(), "Struct literal needs a matching struct type and field count");
		}
		const bool                 isRange     = analyzer.program.rangeEndpoint(*hint) != nullptr;
		bool                       b_continues = true;
		std::optional<BodyChecker> opt_unreachable;
		for (std::size_t i = 0; i < literal.fields.size(); ++i) {
			const Candidate member = analyzer.members(*hint, td->fields[i].name.getNameKey(), SymbolKind::Field).front();
			analyzer.requireAccess(*member.symbol, context, literal.fields[i]->getSpan());
			const ResolvedType                required = analyzer.substitute(analyzer.declarations.at(member.symbol).requireValueType(), member.arguments);
			BodyChecker                      &path     = onPath(b_continues, opt_unreachable);
			const std::optional<ResolvedType> actual   = path.scalar(*literal.fields[i], &required);
			if (actual) {
				require({ *actual }, { required }, literal.fields[i]->getSpan(), Code::InvalidStructField);
				if (isRange) path.checkFiniteRangeBound(*literal.fields[i], required, Code::InvalidRangeValue);
			}
			b_continues &= actual.has_value();
		}
		return b_continues ? ExpressionInfo{ .types = { *hint } } : ExpressionInfo::never();
	}

	bool BodyChecker::selectsDestination (const IndexExpression &index) const {
		// In a[b[i]] only the outer subscript selects storage. In a[i][j] both do.
		const Expression *part = writeTarget;
		while (part) {
			if (part == &index) return true;
			if (const auto *parent = dynamic_cast<const IndexExpression *>(part))
				part = parent->array.get();
			else if (const auto *field = dynamic_cast<const FieldAccessExpression *>(part)) {
				part = field->receiver.get();
				if (const auto receiver = locate(*part); receiver && readType(receiver->place, receiver->type).objectReference()) return false;
			} else
				break;
		}
		return false;
	}

	ExpressionInfo BodyChecker::indexExpression (const IndexExpression &subscript) {
		const ExpressionInfo ei_array = scalarInfo(*subscript.array);
		if (ei_array.types.size() != 1) {
			std::optional<BodyChecker> opt_unreachable;
			onPath(false, opt_unreachable).scalar(*subscript.index);
			return ExpressionInfo::never();
		}
		const ResolvedType &array = ei_array.types.front();
		if (array.declaration && !array.array()) {
			const std::vector<Candidate> v_getters = analyzer.members(array, toString(OIndexRead), SymbolKind::Operator);
			if (v_getters.empty()) fail(Code::InvalidIndex, subscript.getSpan(), "This type has no index getter");
			std::optional<BodyChecker> opt_unreachable;
			BodyChecker               &bc_index = onPath(ei_array.fallsThrough, opt_unreachable);
			ExpressionInfo ei_element = bc_index.invoke(v_getters.front().symbol->name, subscript.getSpan(), { { .expression = subscript.index } }, v_getters);
			ei_element.indexed        = bc_index.indexAccess(ei_element, subscript.getSpan());
			ei_element.storage.reset();
			if (ei_element.fallsThrough) bc_index.mutatingReceiver(*subscript.array, array);
			if (ei_array.receiverFieldPath != ReceiverFieldPath::None) {
				ei_element.receiverFieldPath = ReceiverFieldPath::Indirect;
			}
			ei_element.fallsThrough &= ei_array.fallsThrough;
			return ei_element;
		}
		// Check each coordinate before a later index or the RHS can change the receiver again.
		const ReceiverProofs              proofs = selectsDestination(subscript) ? receiverProofs(subscript.array.get(), true) : ReceiverProofs{};
		std::optional<BodyChecker>        opt_unreachable;
		const std::optional<ResolvedType> opt_index = onPath(ei_array.fallsThrough, opt_unreachable).scalar(*subscript.index);
		if ((opt_index && !opt_index->integer()) || !array.array()) {
			fail(Code::InvalidIndex, subscript.getSpan(), "Indexing requires an array and an integer index");
		}
		if (ei_array.fallsThrough && opt_index) requireReceiverProofs(proofs, "Receiver storage must remain present while evaluating the assignment index");
		ExpressionInfo ei_element = { .types = { array.element() }, .receiverFieldPath = ei_array.receiverFieldPath, .finalField = ei_array.finalField };
		const bool     fixedLocal = ei_array.storage && ei_array.storage->backingLocal && ei_array.storage->type.borrowableFixedArray();
		if (ei_array.storage && (fixedLocal || array.borrowableGrowableArray())) {
			const AddressableStorage &base = *ei_array.storage;
			ei_element.storage             = AddressableStorage{ .type            = array.element(),
			                                                     .region          = fixedLocal ? base.region : StorageRegion{ .depth = scopes.size() },
			                                                     .writable        = base.writable,
			                                                     .backingLocal    = base.backingLocal,
			                                                     .objectField     = base.objectField,
			                                                     .growableElement = !fixedLocal };
			// Shifting an outer row can move a nested buffer to a new index without invalidating its borrows.
			if (base.backingLocal && !base.growableElement) {
				BorrowTarget &target = ei_element.storage->target;
				target               = { .aggregateRoot = base.backingLocal, .path = base.target.path };
				target.path.push_back(indexSegment(*subscript.index));
			}
		}
		if (ei_element.types.front().nullable()) {
			if (const auto place = locate(subscript); place && place->place.stable()) narrowRead(ei_element, place->place);
		}
		const ResolvedType &view = ei_element.types.front();
		if (!ei_array.arrayShapes.empty() && hasArrayShape(view)) ei_element.arrayShapes = { refineShape(view, ei_array.arrayShapes.front().element()) };
		ei_element.fallsThrough = ei_array.fallsThrough && opt_index.has_value();
		return ei_element;
	}

}
