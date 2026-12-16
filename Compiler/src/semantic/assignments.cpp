// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/Bindings.rst

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_reference.hpp>
#include <cde/cloth_diagnostic.hpp>
#include <cde/syntax_errors.hpp>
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
	const Binding *BodyChecker::assignmentBinding (const Token &target) const {
		const Binding *b_local = local(target.getNameKey());
		if (b_local && b_local->deferred)
			fail(Code::BlockAssignment, target.getSpan(), "Cannot assign to deferred binding '" + target.getLexeme() + "'", b_local->name);
		return b_local;
	}

	void BodyChecker::assignmentTarget (const Token &target) {
		const ExpressionInfo ei_binding = name(target, NameUse::Assignment);
		checkFieldWrite(ei_binding, target.getSpan());
		if (pd_default && readOnlyDefaultRoot(NameExpression(target))) {
			fail(Code::InvalidParameterDefault, target.getSpan(), "Parameter defaults can only read the receiver and earlier parameters", &pd_default->name);
		}
		if (const Binding *b_local = assignmentBinding(target); b_local && !b_local->mutableBinding) {
			const CallableSignature *cs_signature = callable(context);
			const bool               b_parameter  = cs_signature && std::ranges::any_of(cs_signature->parameters, [&] (const ParameterDeclaration &parameter) {
				                         return &parameter.name == b_local->name;
			                                        });
			const std::string        s_kind       = b_parameter ? std::format("{} parameter", toString(KFinal)) : "immutable binding";
			throw cde::ClothDiagnostic(Code::ImmutableBinding, std::format("Cannot reassign {} '{}'", s_kind, target.getLexeme()),
			                           { { .span = b_local->name->getSpan(), .text = s_kind + " declared here" },
			                             { .span = target.getSpan(), .text = "reassigned here" } });
		}
		if (!ei_binding.binding && (!ei_binding.symbol || ei_binding.symbol->kind != SymbolKind::Field)) {
			fail(Code::ExpectedBinding, target.getSpan(), "Expected a writable binding");
		}
	}

	void BodyChecker::assign (const Token &name, const std::optional<ResolvedType> &value, const Expression *source, const std::size_t slot,
	                          const std::optional<ResolvedType> &represented) {
		assignmentTarget(name);
		if (const Binding *b_local = local(name.getNameKey())) {
			if (value && b_local->type) require({ *value }, { *b_local->type }, name.getSpan());
			const StoragePlace place{ .root = b_local->storageRoot() };
			invalidate(place);
			if (represented)
				fs_flow.narrowed.insert_or_assign({ .root = b_local->valueRoot(), .path = {}, .fact = PlaceFact::RepresentedType },
				                                  FlowFact{ .type = *represented });
			if (b_local->type) {
				writeBorrowedSlot(*b_local->type, { .slot = place.root });
				setPresence(place, *b_local->type, value);
				if (value && source) {
					receiveShape(*b_local->valueRoot(), *b_local->type, shapeOf(*source, *value, slot), source->getSpan());
					if (record && b_constraintCandidate) {
						const auto       *list      = dynamic_cast<const ResultListExpression *>(source);
						const Expression &candidate = list ? *list->values.at(slot) : *source;
						checkConstraintWrite(name, *b_local->name, bf_facts.expressions.at(&candidate).numericConstant, candidate.getSpan());
					}
				}
			}
		} else if (value) {
			if (const std::optional<TypedPlace> tp_target = locate(NameExpression(name))) {
				require({ *value }, { tp_target->type }, name.getSpan());
				invalidate(tp_target->place);
				setPresence(tp_target->place, tp_target->type, value);
			}
		}
	}

	bool BodyChecker::checkAssignment (const AssignmentStatement &assignment) {
		const Binding *binding                     = assignmentBinding(assignment.name);
		b_constraintCandidate                      = binding && bf_facts.bindingConstraints.contains(binding->name);
		const std::optional<TypedPlace>   tp_field = binding ? std::nullopt : locate(NameExpression(assignment.name));
		const std::optional<ResolvedType> opt_type = binding  ? binding->type :
		                                             tp_field ? tp_field->type :
		                                                        name(assignment.name, NameUse::Assignment).types.front();
		if (assignment.compoundOperator) {
			const auto [target, right] = updateOperands(assignment);
			if (const std::optional<ResolvedType> opt_left = scalar(*target)) {
				if (const std::optional<ExpressionInfo> opt_update = updateOperator(assignment, *opt_left, *assignment.compoundOperator, right)) {
					assign(assignment.name, opt_left);
					if (binding && opt_update->fallsThrough) checkConstraintWrite(assignment.name, *binding->name, {}, assignment.getSpan());
					return opt_update->fallsThrough;
				}
			}
		}
		const bool           pointer  = binding && opt_type && opt_type->pointerDepth();
		const ExpressionInfo ei_value = scalarInfo(*assignment.value, opt_type ? &*opt_type : nullptr, {}, pointer);
		assign(assignment.name, ei_value.fallsThrough ? std::optional{ ei_value.types.front() } : std::nullopt, assignment.value.get(), 0,
		       ei_value.representedType);
		if (pointer && ei_value.fallsThrough) {
			checkPointerStore(binding->pointerRegions, ei_value.borrow.regions, *assignment.value);
			recordPointerValue({ .root = binding->storageRoot() }, *opt_type, ei_value.borrow);
		}
		return ei_value.fallsThrough;
	}

	bool BodyChecker::checkUpdate (const UpdateStatement &update) {
		const Binding *binding = assignmentBinding(update.name);
		b_constraintCandidate  = binding && bf_facts.bindingConstraints.contains(binding->name);
		if (!binding && !locate(*update.target)) name(update.name, NameUse::Assignment);
		const ExpressionInfo read = scalarInfo(*update.target);
		if (!read.fallsThrough) {
			assign(update.name, std::nullopt);
			return false;
		}
		const ResolvedType                 &type     = read.types.front();
		const std::optional<ExpressionInfo> overload = updateOperator(update, type, update.op, nullptr);
		if (!overload && !analyzer.numeric(type)) {
			requirePresentOperand(type, update.getSpan());
			fail(Code::UnaryOperand, update.op.getSpan(), "Update needs a numeric binding or a matching operator");
		}
		assign(update.name, type);
		if (overload && !overload->fallsThrough) return false;
		if (binding && b_constraintCandidate) {
			const NumericConstant candidate = overload ? NumericConstant{} :
			                                             numericStep(read.numericConstant, type, update.op.getOperator(), analyzer.program.layout);
			checkConstraintWrite(update.name, *binding->name, candidate, update.getSpan());
		}
		return true;
	}

	bool BodyChecker::receive (const std::vector<ReceivingTarget> &targets, const Expression &producer, const std::vector<TypeReference> *annotations,
	                           const bool mutableBinding) {
		ResultTypes expected;
		if (annotations) {
			if (annotations->size() > 1 && annotations->size() != targets.size())
				fail(Code::ReceptionAnnotations, producer.getSpan(), "Specify one type per result or one shared type for a scalar");
			for (const TypeReference &annotation : *annotations) {
				ResolvedType type = bodyType(annotation);
				if (type.name == toString(KVoid)) fail(Code::VoidType, annotation.getSpan(), "A binding requires a value type");
				expected.push_back(std::move(type));
			}
		} else {
			for (const ReceivingTarget &target : targets) {
				if (std::holds_alternative<ReceivingTarget::Discard>(target.value))
					expected.emplace_back();
				else if (const Binding *binding = assignmentBinding(target.getToken())) {
					expected.push_back(binding->type.value_or(ResolvedType{}));
					b_constraintCandidate |= bf_facts.bindingConstraints.contains(binding->name);
				} else
					expected.push_back(name(target.getToken(), NameUse::Assignment).types.front());
			}
		}
		const bool           b_shared     = annotations && expected.size() == 1;
		const auto           it_first     = std::ranges::find_if(expected, [] (const ResolvedType &type) { return !type.name.empty(); });
		const ResolvedType  *rt_broadcast = (!annotations || b_shared) && it_first != expected.end() ? &*it_first : nullptr;
		const ExpressionInfo result       = expression(producer, expected.empty() || b_shared ? nullptr : &expected, false, {}, rt_broadcast);
		if (!result.fallsThrough) {
			for (std::size_t st_slot = 0; st_slot < targets.size(); ++st_slot) {
				if (std::holds_alternative<ReceivingTarget::Discard>(targets[st_slot].value)) continue;
				const Token &t_target = targets[st_slot].getToken();
				if (annotations) {
					bind(t_target, expected.empty() ? std::nullopt : std::optional{ expected[expected.size() == 1 ? 0 : st_slot] }, mutableBinding);
				} else {
					assign(t_target, std::nullopt);
				}
			}
			return false;
		}
		if (result.resultKind() == ResultKind::Empty) fail(Code::VoidValue, producer.getSpan(), "Assignment requires a value");
		const bool broadcast = result.resultKind() == ResultKind::Single;
		if (!broadcast && result.types.size() != targets.size()) fail(Code::ReceptionArity, producer.getSpan(), "Target count does not match result count");
		if (annotations && !expected.empty() && ((broadcast && expected.size() > 1) || (!broadcast && expected.size() == 1)))
			fail(Code::ReceptionAnnotations, producer.getSpan(), "Use one shared annotation for a scalar or one annotation per result");
		// Validate every destination type before checking any of the individual stores.
		for (std::size_t i = 0; i < targets.size() && !expected.empty(); ++i) {
			const ResolvedType &required = expected[expected.size() == 1 ? 0 : i];
			if (!required.name.empty()) require({ result.types[broadcast ? 0 : i] }, { required }, producer.getSpan());
		}
		const FunctionBlockExpression            *fb_block    = annotations ? dynamic_cast<const FunctionBlockExpression *>(&producer) : nullptr;
		const std::shared_ptr<const WriteEffects> we_presence = fb_block ? deferredPresenceWrites(*fb_block) : nullptr;
		for (std::size_t i = 0; i < targets.size(); ++i) {
			const ResolvedType &actual   = result.types[broadcast ? 0 : i];
			const ResolvedType *required = expected.empty() ? nullptr : &expected[expected.size() == 1 ? 0 : i];
			if (std::holds_alternative<ReceivingTarget::Discard>(targets[i].value)) continue;
			const Token &target = targets[i].getToken();
			if (fb_block) {
				bindDeferred(target, required ? *required : actual, mutableBinding, { .block = fb_block, .resultIndex = broadcast ? 0 : i }, we_presence);
			} else if (annotations) {
				if (!required) {
					const auto *rl_values = dynamic_cast<const ResultListExpression *>(&producer);
					checkInferredBinding(actual, rl_values && !broadcast ? rl_values->values[i]->getSpan() : producer.getSpan());
				}
				bind(target, required ? *required : actual, mutableBinding);
				receiveShape(target, required ? *required : actual, shapeOf(producer, actual, broadcast ? 0 : i), producer.getSpan());
				if (const std::optional<ResolvedType> opt_meta = result.representedAt(broadcast ? 0 : i))
					fs_flow.narrowed.insert_or_assign({ .root = &target, .path = {}, .fact = PlaceFact::RepresentedType }, FlowFact{ .type = *opt_meta });
				if (required) setPresence({ .root = &target }, *required, actual);
			} else
				assign(target, actual, &producer, broadcast ? 0 : i, result.representedAt(broadcast ? 0 : i));
		}
		return true;
	}

	void BodyChecker::checkFieldWrite (const ExpressionInfo &target, const TokenSpan &span, bool writesStorage) const {
		if (context.kind == SymbolKind::Operator && context.name.getOperator() == OIndexValidate && target.receiverFieldPath == ReceiverFieldPath::Stored)
			fail(Code::InvalidOperatorDeclaration, span, "An index validator can only read its receiver", &context.name);
		if (rp_receiverPhase == ReceiverPhase::FieldInitializer && target.receiverFieldPath != ReceiverFieldPath::None) {
			fail(Code::PartialClassInstance, span, "Instance fields are read-only during field initialization");
		}
		if (writesStorage && target.finalField) {
			const Token &name = target.finalField->name;
			if (target.constantField()) fail(Code::ImmutableBinding, span, "Cannot modify a field of a constant", &name);
			if (std::holds_alternative<const EnumFieldDeclaration *>(target.finalField->declaration))
				fail(Code::InvalidFieldTarget, span, "Enum cases and payload fields are read-only", &name);
			fail(Code::ImmutableBinding, span, std::format("Cannot modify {} field '{}'", toString(KFinal), name.getLexeme()), &name);
		}
	}

	void BodyChecker::writable (const Expression &target) {
		if (const auto *guard = dynamic_cast<const GuardedReceiver *>(&target)) {
			if (record) bf_facts.writableGuards.insert(guard);
			return writable(*guard->source);
		}
		if (isDereference(target)) return;
		if (const auto *field = dynamic_cast<const FieldAccessExpression *>(&target)) {
			const auto   *facts  = record ? &bf_facts.expressions : ef_probeConstants;
			const Symbol *symbol = facts && facts->contains(field) ? facts->at(field).symbol : makeProbe(ef_probeConstants).field(*field).symbol;
			if (symbol && symbol->kind == SymbolKind::Constant)
				fail(Code::ImmutableBinding, field->name.getSpan(), "Cannot assign to a constant", &symbol->name);
			if (!symbol || symbol->kind != SymbolKind::Field || std::holds_alternative<const EnumFieldDeclaration *>(symbol->declaration)) {
				fail(Code::InvalidFieldTarget, field->name.getSpan(), "Enum cases and payload fields are read-only");
			}
			if (!std::holds_alternative<const StructFieldDeclaration *>(symbol->declaration)) {
				return;
			}
			writable(*field->receiver);
		} else if (const auto *index = dynamic_cast<const IndexExpression *>(&target)) {
			if (const auto it = bf_facts.expressions.find(&target); record && it != bf_facts.expressions.end() && it->second.indexed)
				fail(Code::InvalidIndex, target.getSpan(), "An index getter returns a copy");
			writable(*index->array);
		} else if (const auto *name = dynamic_cast<const NameExpression *>(&target)) {
			if (const Binding *b = local(name->name.getNameKey()); b && (!b->mutableBinding || b->deferred)) {
				fail(Code::ImmutableBinding, name->getSpan(), "Cannot modify an immutable value", b->name);
			}
		} else {
			fail(Code::InvalidFieldTarget, target.getSpan(), "Assignment needs writable storage");
		}
	}

	void BodyChecker::requireStoredValue (const ResolvedType &expected, const ResolvedType &actual, const TokenSpan &span, const Code code) const {
		if (analyzer.accepts(expected, actual)) return;
		const std::string s_message = std::format("{} requires '{}', got '{}'", code == Code::InvalidArray ? "Array element" : "Field assignment",
		                                          expected.spelling(), actual.spelling());
		throw cde::ClothDiagnostic(code, s_message, { { .span = span, .text = code == Code::InvalidArray ? "here" : "field use here" } });
	}

	// The outer pointer may borrow longer-lived storage. Deeper levels describe writable pointer slots:
	// reading and writing through the same slot must agree on the lifetime it can hold.
	void BodyChecker::checkPointerStore (const std::vector<StorageRegion> &destination, const std::vector<StorageRegion> &source, const Expression &value) {
		if (dynamic_cast<const NullLiteral *>(&value) || (!source.empty() && source.back().absent())) return;
		if (destination.empty() || destination.size() != source.size() || !source.back().outlives(destination.back()) ||
		    !std::equal(source.begin(), source.end() - 1, destination.begin()))
			fail(Code::PointerLifetime, value.getSpan(), "The pointer target may not live long enough for this storage");
	}

	std::optional<ExpressionInfo> BodyChecker::updateOperator (const Statement &statement, const ResolvedType &receiver, const Token &op,
	                                                           const ExpressionPtr &rhs) {
		const std::vector<Candidate> candidates = analyzer.members(receiver, op.getNameKey(), SymbolKind::Operator);
		if (candidates.empty()) {
			return std::nullopt;
		}
		std::vector<CallArgument> arguments;
		if (rhs) {
			arguments.push_back({ .expression = rhs });
		}
		ExpressionInfo selected;
		try {
			selected = invoke(op, statement.getSpan(), arguments, candidates);
		} catch (const cde::ClothDiagnostic &error) {
			if (error.getCode() == Code::NoMatchingCall || error.getCode() == Code::CallArity) return {};
			if (error.getCode() == Code::AmbiguousCall) fail(Code::OperatorMatch, op.getSpan(), "Ambiguous update operator '" + op.getLexeme() + "'");
			throw;
		}
		if (record) {
			bf_facts.writes[&statement] = selected;
		}
		return selected;
	}

	bool BodyChecker::writeMember (const Statement &statement, const ExpressionPtr &target, const Token &op, const ExpressionPtr &rhs,
	                               const ExpressionPtr &compound) {
		if (const auto *scoped = dynamic_cast<const ProviderAccessExpression *>(target.get())) {
			if (const auto scope = scopeReceiver(*scoped->receiver)) declaredValue(scoped->name, NameUse::Assignment, scope->members(scoped->name));
			throw cde::SyntaxErrors::readOnlyProvider(scoped->name);
		}
		if (readOnlyDefaultRoot(*target)) {
			fail(Code::InvalidParameterDefault, target->getSpan(), "Parameter defaults can only read the receiver and earlier parameters", &pd_default->name);
		}
		// The store checker reuses the captured receiver while checking both the target and the write.
		std::optional<CapturedOperand> opt_array;
		BodyChecker                    bc_store = *this;
		bc_store.writeTarget                    = target.get();
		if (const auto *index = dynamic_cast<const IndexExpression *>(target.get())) {
			const ExpressionInfo ei_array = bc_store.scalarInfo(*index->array);
			if (ei_array.fallsThrough && !ei_array.types.front().array() && ei_array.types.front().declaration) {
				fs_flow = std::move(bc_store.fs_flow);
				return writeIndex(statement, target, ei_array, op, rhs, compound);
			}
			opt_array.emplace(CapturedOperand{ .node = index->array.get(), .value = ei_array, .previous = captured });
			bc_store.captured = &*opt_array;
		}
		const bool            indirect  = dynamic_cast<const IndirectWriteStatement *>(&statement);
		const ExpressionInfo  ei_target = bc_store.scalarInfo(*target, nullptr, {}, indirect);
		bc_store.writeTarget            = nullptr;
		const CapturedOperand co_target{ .node = target.get(), .value = ei_target, .previous = bc_store.captured };
		bc_store.captured      = &co_target;
		const bool b_continues = bc_store.writeStorage(statement, target, ei_target, op, rhs, compound);
		fs_flow                = std::move(bc_store.fs_flow);
		return b_continues;
	}

	bool BodyChecker::writeStorage (const Statement &statement, const ExpressionPtr &target, const ExpressionInfo &selected, const Token &op,
	                                const ExpressionPtr &rhs, const ExpressionPtr &compound) {
		const bool callTarget = dynamic_cast<const CallExpression *>(target.get());
		if (callTarget && (!selected.storage || !selected.storage->writable))
			fail(Code::InvalidStorageReference, target->getSpan(), "Writing to a call result requires a writable reference result");
		if (!selected.fallsThrough) {
			if (rhs) {
				BodyChecker bc_unreachable = *this;
				bc_unreachable.we_capture  = nullptr;
				bc_unreachable.scalar(*rhs);
			}
			return false;
		}
		checkFieldWrite(selected, target->getSpan());
		const ResolvedType &rt        = selected.types.front();
		const bool          b_element = dynamic_cast<const ElementAssignmentStatement *>(&statement) != nullptr;
		// An indexed store diagnoses an incompatible value before checking the mutability of its root.
		const bool b_plainElement = b_element && rhs && !compound;
		if (!callTarget && !b_plainElement) writable(*target);
		const auto *indirect = (callTarget || isDereference(*target)) && selected.storage ? &*selected.storage : nullptr;
		if (indirect && !indirect->writable) fail(Code::ImmutableBinding, target->getSpan(), "Cannot write through a pointer to read-only storage");
		const std::optional<TypedPlace> tp_target =
		    indirect && indirect->target.slot ? TypedPlace{ .place = { .root = indirect->target.slot }, .type = indirect->type } : locate(*target);
		const ResolvedType &rt_storage  = indirect ? indirect->type : tp_target ? tp_target->type : rt;
		const bool          stablePlace = tp_target && tp_target->place.stable();
		const auto          finishWrite = [&] (const std::optional<ResolvedType> &value, const PointerBorrow &borrow, bool stable) {
			if (tp_target)
				invalidate(tp_target->place);
			else if (!indirect)
				invalidateShared();
			if (indirect) writeBorrowedSlot(rt_storage, indirect->target);
			if (stablePlace && stable) {
				setPresence(tp_target->place, rt_storage, value);
				if (indirect) recordPointerValue(tp_target->place, rt_storage, borrow);
			}
		};
		if (compound || !rhs) {
			if (const std::optional<ExpressionInfo> opt_call = updateOperator(statement, rt, op, rhs)) {
				if (opt_call->fallsThrough) finishWrite({}, {}, false);
				return opt_call->fallsThrough;
			}
		}
		if (compound || rhs) {
			const Expression &e_value = compound ? *compound : *rhs;
			// The store uses the captured address. A later read must still reach that address through the same receiver or pointer.
			const bool    trackAddress = stablePlace && (indirect ? tp_target->place.dereferences != 0 : rt_storage.nullable());
			WriteEffects  rhsWrites;
			WriteEffects *outer = we_capture;
			if (trackAddress) we_capture = &rhsWrites;
			const ExpressionInfo incoming = scalarInfo(e_value, &rt_storage, {}, rt_storage.pointerDepth());
			bool                 stable   = true;
			if (trackAddress) {
				we_capture = outer;
				if (outer) outer->include(rhsWrites);
				StoragePlace address = tp_target->place;
				if (indirect)
					--address.dereferences;
				else if (!address.path.empty() && !isIndexSegment(address.path.back()))
					// The store replaces the field's value. Only a different owner can redirect the next read.
					address.path.pop_back();
				stable = !writesPlace(rhsWrites, address);
			}
			const std::optional<ResolvedType> opt_value = incoming.fallsThrough ? std::optional{ incoming.types.front() } : std::nullopt;
			if (opt_value) {
				if (callTarget)
					require({ *opt_value }, { rt_storage }, rhs->getSpan());
				else
					requireStoredValue(rt_storage, *opt_value, rhs->getSpan(), b_element ? Code::InvalidArray : Code::InvalidStructField);
				if (rt_storage.pointerDepth()) checkPointerStore(selected.slotRegions(), incoming.borrow.regions, e_value);
				const ResolvedType shape = shapeOf(e_value, *opt_value);
				const TokenSpan    span  = e_value.getSpan();
				if (!selected.arrayShapes.empty()) refineShape(selected.arrayShapes.front(), shape, &span);
				rowShape(*target, e_value, shape);
			}
			if (b_plainElement) writable(*target);
			if (opt_value) finishWrite(opt_value, incoming.borrow, stable);
			return opt_value.has_value();
		}
		if (!analyzer.numeric(rt)) {
			requirePresentOperand(rt, target->getSpan());
			fail(Code::UnaryOperand, op.getSpan(), "Update needs a numeric target");
		}
		finishWrite(rt, {}, true);
		return true;
	}
}
