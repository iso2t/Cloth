// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/Bindings.rst

#include <algorithm>
#include <compare>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_reference.hpp>
#include <cde/cloth_diagnostic.hpp>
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
		std::partial_ordering compareNumbers (const NumericConstant &left, const NumericConstant &right) {
			if (const auto *integer = std::get_if<IntegerConstant>(&left)) return compareIntegers(*integer, std::get<IntegerConstant>(right)) <=> 0;
			return std::get<double>(left) <=> std::get<double>(right);
		}
	}

	void duplicateBinding (const Token &name, const Token &previous) {
		throw cde::ClothDiagnostic(Code::DuplicateBinding, std::format("Binding '{}' is already declared in this scope", name.getLexeme()),
		                           { { .span = previous.getSpan(), .text = "first declared here" },
		                             { .span = name.getSpan(), .text = "declared again here" } });
	}

	const Binding *BodyChecker::local (const std::string &name) const {
		for (const auto &scope : std::views::reverse(scopes)) {
			const auto binding = scope.find(name);
			if (binding != scope.end()) {
				return &binding->second;
			}
		}
		return nullptr;
	}

	void BodyChecker::checkBindingName (const Token &name) const {
		if (const auto it_bound = scopes.back().find(name.getNameKey()); it_bound != scopes.back().end()) duplicateBinding(name, *it_bound->second.name);
	}

	Binding &BodyChecker::bind (const Token &name, std::optional<ResolvedType> type, const bool mutableBinding, const bool deferred) {
		if (type && type->parameter) type = analyzer.boundShape(*type);
		const auto [entry, inserted] = scopes.back().emplace(
		    name.getNameKey(),
		    Binding{
		        .type = std::move(type), .name = &name, .mutableBinding = mutableBinding, .deferred = deferred, .storageRegion = { .depth = scopes.size() } });
		if (!inserted) {
			duplicateBinding(name, *entry->second.name);
		}
		if (record && entry->second.type) bf_facts.localTypes[&name] = *entry->second.type;
		return entry->second;
	}

	void BodyChecker::bindDeferred (const Token &name, std::optional<ResolvedType> type, const bool mutableBinding, DeferredBinding result,
	                                const std::shared_ptr<const WriteEffects> &presenceWrites) {
		Binding &b_binding       = bind(name, std::move(type), mutableBinding, true);
		b_binding.effects        = we_deferred;
		b_binding.presenceWrites = presenceWrites;
		if (record) bf_facts.deferredBindings.insert_or_assign(&name, result);
	}

	bool BodyChecker::containsNullability (const ResolvedType &type) const {
		if (type.pointerDepth()) return type.nullable();
		ResolvedType rt_element = type;
		rt_element.suffixes.clear();
		return analyzer.mayBeAbsent(rt_element) || std::ranges::find(type.suffixes, TypeSuffix{ NullableSuffix{} }) != type.suffixes.end();
	}

	void BodyChecker::checkInferredBinding (const ResolvedType &type, const TokenSpan &span) const {
		if (containsNullability(type)) fail(Code::ExplicitNullableType, span, "A nullable value requires an explicit destination type");
	}

	void BodyChecker::collectConstraintOperands (const Expression &operand, std::vector<const Expression *> &constants, bool &dependent) const {
		constants.push_back(&operand);
		if (const auto *unary = dynamic_cast<const UnaryExpression *>(&operand)) {
			collectConstraintOperands(*unary->operand, constants, dependent);
		} else if (const auto *binary = dynamic_cast<const BinaryExpression *>(&operand)) {
			collectConstraintOperands(*binary->left, constants, dependent);
			collectConstraintOperands(*binary->right, constants, dependent);
		} else if (const auto *cast = dynamic_cast<const CastExpression *>(&operand)) {
			dependent |= bodyType(cast->target).dependent();
			collectConstraintOperands(*cast->operand, constants, dependent);
		} else if (const auto *provider = dynamic_cast<const ProviderAccessExpression *>(&operand); provider && !scopeReceiver(*provider->receiver)) {
			// Built-in metadata can describe a type or stored local without reading a runtime value.
			if (const std::optional<ResolvedType> type = receiverType(*provider->receiver)) {
				dependent |= type->dependent();
				return;
			}
			if (const auto *name = dynamic_cast<const NameExpression *>(provider->receiver.get())) {
				const Binding *binding = local(name->name.getNameKey());
				if (binding && !binding->deferred && binding->type) {
					dependent |= binding->type->dependent();
					return;
				}
			}
			collectConstraintOperands(*provider->receiver, constants, dependent);
		} else if (!isPrimitiveLiteral(operand)) {
			if (isDeclarationName(operand)) {
				BodyChecker          probe = makeProbe(nullptr);
				const ExpressionInfo info  = probe.scalarInfo(operand);
				if (info.symbol && (info.symbol->kind == SymbolKind::Constant || info.symbol->kind == SymbolKind::EnumCase)) return;
				if (const Binding *binding = storageBinding(info.binding); binding && binding->constantText) return;
			}
			fail(Code::InvalidBindingConstraint, operand.getSpan(), "A constraint endpoint must be a compile-time numeric constant");
		}
	}

	void BodyChecker::checkBindingConstraint (const BindingDeclaration &declaration, const std::optional<ResolvedType> &type) const {
		const BindingOption &option = declaration.options.front();
		if (!type || !analyzer.numeric(*type) || dynamic_cast<const FunctionBlockExpression *>(declaration.initializer.get()))
			fail(Code::InvalidBindingConstraint, option.span,
			     "A constraint requires an explicitly typed, non-null scalar numeric local with an eager initializer", &declaration.name);
		const auto *range = dynamic_cast<const BinaryExpression *>(option.value.get());
		if (!range || (range->op.getOperator() != ORange && range->op.getOperator() != ORangeInclusive))
			fail(Code::InvalidBindingConstraint, option.value->getSpan(),
			     std::format("A constraint requires an inline range using '{}' or '{}'", toString(ORange), toString(ORangeInclusive)));

		std::vector<const Expression *> constants;
		bool                            dependent = type->dependent();
		collectConstraintOperands(*range->left, constants, dependent);
		collectConstraintOperands(*range->right, constants, dependent);
		// The same declaration can have different bounds in each concrete instance.
		if (dependent) return;

		// Bounds describe storage. Checking them must not change the flow state leading into the initializer.
		BodyChecker     bounds = *this;
		ExpressionFacts scratch;
		bounds.we_capture          = nullptr;
		bounds.ef_probeConstants   = &scratch;
		bounds.b_inferenceDefaults = false;
		bounds.b_constraintBounds  = true;
		ExpressionFacts &facts     = record ? bf_facts.expressions : scratch;
		bounds.checkRangeBounds(*range, &*type, Code::InvalidBindingConstraint);
		for (const Expression *operand : constants) {
			if (const auto it = facts.find(operand); it != facts.end()) {
				const ExpressionInfo &info = it->second;
				if (!std::holds_alternative<std::monostate>(info.numericConstant)) continue;
				// A numeric query may describe a type, constant string, or the fixed list of enum cases.
				if ((info.representedType && !info.symbol) || constantText(*operand, facts)) continue;
				if (const auto *access = dynamic_cast<const ProviderAccessExpression *>(operand);
				    access && !info.symbol && access->name.getNameKey() == provider::S_VALUES && info.types.size() == 1 && info.types.front().array() &&
				    info.types.front().element().enumeration())
					continue;
			}
			fail(Code::InvalidBindingConstraint, operand->getSpan(), "A constraint endpoint must be a compile-time numeric constant");
		}
		const auto endpoint = [&] (const Expression &operand) -> const NumericConstant & {
			const NumericConstant &value = facts.at(&operand).numericConstant;
			if (const auto *integer = std::get_if<IntegerConstant>(&value);
			    integer && (compareIntegers(*integer, std::get<IntegerConstant>(numericLimit(*type, analyzer.program.layout, false))) < 0 ||
			                compareIntegers(*integer, std::get<IntegerConstant>(numericLimit(*type, analyzer.program.layout, true))) > 0))
				fail(Code::IntegerRange, operand.getSpan(), "Constraint endpoint is outside " + type->spelling());
			return value;
		};
		const NumericConstant      &lower = endpoint(*range->left), &upper = endpoint(*range->right);
		const bool                  inclusive = range->op.getOperator() == ORangeInclusive;
		const std::partial_ordering order     = compareNumbers(lower, upper);
		if (order > 0 || (!inclusive && order == 0))
			fail(Code::InvalidBindingConstraint, range->getSpan(),
			     inclusive ? "The lower constraint bound must be at most the upper bound" :
			                 "The lower constraint bound must be less than the exclusive upper bound");
		if (record)
			bf_facts.bindingConstraints.insert_or_assign(&declaration.name,
			                                             BindingConstraint{ .lower = lower, .upper = upper, .upperInclusive = inclusive, .span = option.span });
	}

	void BodyChecker::checkConstraintWrite (const Token &write, const Token &declaration, const NumericConstant &value, const TokenSpan &span) {
		if (!record) return;
		const auto it = bf_facts.bindingConstraints.find(&declaration);
		if (it == bf_facts.bindingConstraints.end()) return;
		if (std::holds_alternative<std::monostate>(value)) {
			bf_facts.constraintChecks.insert_or_assign(&write, &declaration);
			return;
		}
		const BindingConstraint    &constraint = it->second;
		const std::partial_ordering upper      = compareNumbers(value, constraint.upper);
		if (!(compareNumbers(constraint.lower, value) <= 0 && (constraint.upperInclusive ? upper <= 0 : upper < 0)))
			throw cde::ClothDiagnostic(Code::BindingConstraintViolation, std::format("Value is outside the constraint on '{}'", declaration.getLexeme()),
			                           { { .span = span, .text = "this value is outside the interval" },
			                             { .span = constraint.span, .text = "constraint declared here" } });
		bf_facts.constraintChecks.erase(&write);
		const Binding *binding = storageBinding(&declaration);
		fs_flow.narrowed.insert_or_assign({ .root = binding ? binding->valueRoot() : &declaration, .fact = PlaceFact::ConstrainedValue },
		                                  FlowFact{ .type = bf_facts.localTypes.at(&declaration), .number = value });
	}

	bool BodyChecker::checkBinding (const BindingDeclaration &declaration) {
		std::optional<ResolvedType> annotation;
		if (declaration.type) annotation = bodyType(*declaration.type);
		const bool constrained = !declaration.options.empty();
		if (constrained) checkBindingConstraint(declaration, annotation);

		if (const auto *block = dynamic_cast<const FunctionBlockExpression *>(declaration.initializer.get())) {
			if (annotation && (annotation->reference() || annotation->pointerDepth()))
				fail(Code::PointerLifetime, declaration.getSpan(), "A local address requires an eager initializer");
			expression(*block);
			bindDeferred(declaration.name, annotation, declaration.isMutable, { .block = block, .resultIndex = 0 }, deferredPresenceWrites(*block));
			return true;
		}
		if (declaration.type && annotation == ResolvedType(KVoid)) fail(Code::VoidType, declaration.type->getSpan(), "A binding requires a value type");

		b_constraintCandidate = constrained;
		const bool alias      = annotation && annotation->reference();
		if (alias) annotation = annotation->element();
		// A shadowing initializer can read the outer binding with the same name.
		const Expression    &initializer      = *declaration.initializer;
		const Expression    *outerInitializer = std::exchange(heapDestination, alias ? nullptr : &initializer);
		const ProbeFacts     facts(*this);
		const ExpressionInfo value               = scalarInfo(initializer, annotation ? &*annotation : nullptr, {}, true);
		heapDestination                          = outerInitializer;
		const std::optional<ResolvedType> actual = value.fallsThrough ? std::optional{ value.types.front() } : std::nullopt;
		if (annotation && actual) {
			if (alias)
				requireReference(value, *annotation, declaration.isMutable, initializer.getSpan());
			else
				require({ *actual }, { *annotation }, initializer.getSpan());
		}
		if (!annotation && actual) checkInferredBinding(*actual, initializer.getSpan());

		const auto &expressions = record ? bf_facts.expressions : *ef_probeConstants;
		auto        text        = !declaration.isMutable && !alias && actual == ResolvedType(KString) ? constantText(initializer, expressions) : std::nullopt;
		Binding    &bound       = bind(declaration.name, annotation ? annotation : actual, declaration.isMutable);
		if (text) bound.constantText = std::make_shared<const std::string>(std::move(*text));
		bound.constrained = constrained;
		if (actual && value.heapResult) {
			// A later declaration or specialization can supply this local. Validate uses once every return contract is known.
			bound.pendingHeapResult = true;
			for (const Token *source : value.heapSources)
				if (analyzer.borrowedLocals.contains(source)) bound.heapSources.insert(source);
			if (!bound.heapSources.empty()) {
				analyzer.borrowedLocals.insert(&declaration.name);
				if (record) bf_facts.aliasedAddressSlots.insert(&declaration.name);
			}
			if (record) analyzer.recordHeapBinding(bf_facts, declaration, *value.heapResult);
		} else if (actual && value.suppliesHeapCell(initializer)) {
			if (value.consumedOwner && *bound.type != *actual)
				fail(Code::InvalidHeapOwnership, initializer.getSpan(), "Moving storage requires the same source and destination type", value.consumedOwner);
			if (bound.type->borrowDepth())
				fail(Code::InvalidHeapOwnership, initializer.getSpan(), "A heap cell requires a value payload with an independent storage lifetime");
			bound.heapAllocation = &declaration.name;
			if (value.consumedOwner) {
				const Binding &source = *storageBinding(value.consumedOwner);
				bound.heapAllocation  = source.valueRoot();
				bound.heapSources     = source.heapSources;
				if (constrained && !source.constrained)
					fail(Code::InvalidHeapOwnership, declaration.options.front().span, "Declare the constraint when allocating the heap cell", source.name);
				bound.constrained = source.constrained;
				if (record && bf_facts.bindingConstraints.contains(source.name)) {
					const BindingConstraint &original = bf_facts.bindingConstraints.at(source.name);
					if (const auto written = bf_facts.bindingConstraints.find(&declaration.name);
					    written != bf_facts.bindingConstraints.end() &&
					    (compareNumbers(original.lower, written->second.lower) != 0 || compareNumbers(original.upper, written->second.upper) != 0 ||
					     original.upperInclusive != written->second.upperInclusive))
						fail(Code::InvalidHeapOwnership, written->second.span, "A moved heap cell keeps its original constraint", source.name);
					bf_facts.bindingConstraints.insert_or_assign(&declaration.name, original);
				}
			}
			if (record) bf_facts.heapOwners[&declaration.name] = bound.heapAllocation;
		}
		if (alias && value.storage) {
			bound.storageRegion  = value.storage->region;
			bound.alias          = value.storage->target;
			bound.unknownStorage = !bound.alias.slot;
			if (record && annotation && (annotation->nullable() || annotation->classReference() || annotation->pointerDepth()))
				bf_facts.aliasedAddressSlots.insert(&declaration.name);
		}
		if (bound.type && bound.type->pointerDepth()) {
			const ResolvedType &type = *bound.type;
			bound.pointerRegions     = alias ? value.slotRegions() : value.borrow.regions;
			// A null or noncontinuing initializer supplies no target. Later writes still have to meet the local's lifetime.
			if (bound.pointerRegions.empty() || bound.pointerRegions.back().absent())
				bound.pointerRegions.assign(type.pointerDepth(), bound.storageRegion);
			else if (!alias && declaration.isMutable)
				bound.pointerRegions.back() = bound.storageRegion;
			if (actual) {
				checkPointerStore(bound.pointerRegions, value.borrow.regions, initializer);
				recordPointerValue({ .root = bound.storageRoot() }, type, value.borrow);
			}
		}

		if (actual && constrained && !value.consumedOwner)
			checkConstraintWrite(declaration.name, declaration.name, value.numericConstant, initializer.getSpan());
		if (actual && !value.consumedOwner)
			receiveShape(declaration.name, annotation ? *annotation : *actual, shapeOf(initializer, *actual), initializer.getSpan());
		if (value.representedType)
			fs_flow.narrowed.insert_or_assign({ .root = &declaration.name, .path = {}, .fact = PlaceFact::RepresentedType },
			                                  FlowFact{ .type = *value.representedType });
		if (annotation) setPresence({ .root = bound.storageRoot() }, *annotation, actual);
		return actual.has_value();
	}

	bool BodyChecker::checkBindingGroup (const BindingGroupDeclaration &group) {
		for (const TypeReference &type : group.types)
			if (type.isReference() || type.getPointerDepth()) fail(Code::InvalidStorageReference, type.getSpan(), "Bind one storage address at a time");
		return receive(group.targets, *group.initializer, &group.types, group.isMutable);
	}
}
