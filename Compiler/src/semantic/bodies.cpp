// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/ControlFlow.rst

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_reference.hpp>
#include <cde/cloth_diagnostic.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/c_interop.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/storage_path.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	BodyChecker::BodyChecker (Analyzer &analyzer, const Symbol &context, BodyFacts &facts, const Substitutions &arguments, DeclarationInfo &signature,
	                          const ResolvedType *attachment, const unsigned operatorWidth) :
	    analyzer(analyzer),
	    context(context),
	    bf_facts(facts),
	    m_arguments(arguments),
	    di_signature(signature),
	    // Only instance bodies use the enclosing type as an implicit receiver.
	    owner(context.kind == SymbolKind::Function || context.kind == SymbolKind::Constant ? nullptr : analyzer.declarations.at(&context).owner),
	    rt_attachment(attachment),
	    u_operatorWidth(operatorWidth),
	    returns(signature.returns) {
		for (ResolvedType &rt_result : returns)
			if (rt_result.parameter) rt_result = analyzer.boundShape(rt_result);
		while (owner && owner->kind != SymbolKind::Type && owner->kind != SymbolKind::State) {
			owner = analyzer.declarations.at(owner).owner;
		}
	}

	void BodyChecker::remember (const Token &use, const Token &declaration) const {
		if (record) {
			bf_facts.references[&use] = &declaration;
		}
	}

	void BodyChecker::checkDefaultName (const Token &name) const {
		if (!pd_default || local(name.getNameKey())) return;
		for (const ParameterDeclaration &pd_parameter : callable(context)->parameters) {
			if (pd_parameter.name.getNameKey() == name.getNameKey()) {
				fail(Code::InvalidParameterDefault, name.getSpan(), "A default can only read earlier parameters", &pd_parameter.name);
			}
		}
	}

	bool BodyChecker::readOnlyDefaultRoot (const Expression &node) const {
		if (!pd_default) return false;
		if (isDereference(node)) return true;
		if (const auto *fa_field = dynamic_cast<const FieldAccessExpression *>(&node)) return readOnlyDefaultRoot(*fa_field->receiver);
		if (const auto *ie_index = dynamic_cast<const IndexExpression *>(&node)) return readOnlyDefaultRoot(*ie_index->array);
		if (const auto *ce_cast = dynamic_cast<const CastExpression *>(&node)) return readOnlyDefaultRoot(*ce_cast->operand);
		if (const auto *gr_receiver = dynamic_cast<const GuardedReceiver *>(&node)) return readOnlyDefaultRoot(*gr_receiver->source);
		if (const auto *ga_access = dynamic_cast<const GuardedAccessExpression *>(&node)) return readOnlyDefaultRoot(*ga_access->continuation);
		const auto *ne_name = dynamic_cast<const NameExpression *>(&node);
		if (!ne_name) return false;
		const std::string &s_name = ne_name->name.getNameKey();
		if (const Binding *b_binding = local(s_name)) {
			return std::ranges::any_of(callable(context)->parameters,
			                           [b_binding] (const ParameterDeclaration &parameter) { return &parameter.name == b_binding->name; });
		}
		return hasInstance() && (s_name == toString(KSelf) || !analyzer.members(selfType(), s_name, SymbolKind::Field).empty());
	}

	ResolvedType BodyChecker::selfType () const {
		if (!owner) {
			fail(Code::ReceiverOutsideMethod, context.name.getSpan(), "No enclosing receiver");
		}
		return analyzer.substitute(analyzer.selfType(*owner, context.name.getSpan()), m_arguments);
	}

	void BodyChecker::checkExtentBindings (const TypeReference &reference) const {
		for (const auto &suffix : reference.getArraySuffixes()) {
			if (!suffix.extent || suffix.extent->value.getType() != TokenType::Identifier) continue;
			const std::string root        = suffix.extent->rootNameKey();
			const Token      *bindingName = nullptr;
			if (const Binding *binding = local(root)) {
				bindingName = binding->name;
			} else if (hasInstance()) {
				const auto fields = analyzer.members(selfType(), root, SymbolKind::Field);
				if (!fields.empty()) bindingName = &fields.front().symbol->name;
			}
			if (bindingName) fail(Code::InvalidArray, suffix.extent->getSpan(), "An array extent requires a declared integer constant", bindingName);
		}
		for (const auto &argument : reference.getTypeArguments()) checkExtentBindings(argument);
	}

	ResolvedType BodyChecker::bodyType (const TypeReference &reference, const bool allowOpen) const {
		checkExtentBindings(reference);
		ResolvedType rt_type = analyzer.checkedType(reference, context, m_arguments, allowOpen, u_operatorWidth);
		if (record && !allowOpen) analyzer.useType(rt_type, context, reference.getSpan());
		if (rt_type.parameter) return analyzer.boundShape(rt_type);
		return rt_type;
	}

	const BodyFacts &BodyChecker::openFacts () const {
		if (u_operatorWidth && !m_arguments.empty()) return analyzer.widthTemplate(context, u_operatorWidth);
		return analyzer.openBody(rt_attachment);
	}

	std::optional<ResolvedType> BodyChecker::receiverClassBound (const Expression &receiver, const ResolvedType &actual) const {
		if (m_arguments.empty()) return {};
		const ExpressionFacts &ef_open = openFacts().expressions;
		const auto             it_open = ef_open.find(&receiver);
		if (it_open == ef_open.end() || it_open->second.types.size() != 1) return {};
		const ResolvedType &rt_open      = it_open->second.types.front();
		const ResolvedType  rt_parameter = rt_open.nullable() ? rt_open.element() : rt_open;
		if (!rt_parameter.parameter || !rt_parameter.suffixes.empty()) return {};
		const ResolvedType          rt_payload = actual.nullable() ? actual.element() : actual;
		std::optional<ResolvedType> opt_class;
		for (ResolvedType rt_bound : analyzer.typeBounds(rt_parameter)) {
			rt_bound = analyzer.substitute(std::move(rt_bound), m_arguments);
			if (rt_bound.nullable()) rt_bound = rt_bound.element();
			if (!rt_bound.suffixes.empty() || !rt_bound.declaration) continue;
			if (!analyzer.accepts(rt_bound, rt_payload))
				fail(Code::InvalidClassMember, receiver.getSpan(), std::format("Type '{}' cannot use the '{}' bound", actual.spelling(), rt_bound.spelling()),
				     &rt_parameter.parameter->name);
			if (asClass(rt_bound.declaration)) opt_class = rt_bound;
		}
		return opt_class;
	}

	bool BodyChecker::hasInstance () const {
		return owner && rp_receiverPhase != ReceiverPhase::ConstructorDefault && rp_receiverPhase != ReceiverPhase::Delegation;
	}

	void BodyChecker::checkFieldRead (const Symbol &field, const Token &use) const {
		if (rp_receiverPhase != ReceiverPhase::FieldInitializer || !field.classFieldIndex || analyzer.declarations.at(&field).owner != owner) return;
		if (!context.classFieldIndex) throw std::logic_error("Class field initializer has no field index");
		if (*field.classFieldIndex >= *context.classFieldIndex) {
			fail(Code::PartialClassInstance, use.getSpan(), std::format("Field '{}' has not been initialized", use.getLexeme()), &field.name);
		}
	}

	void BodyChecker::require (const ResultTypes &actual, const ResultTypes &expected, const TokenSpan &span, const Code code) const {
		if (actual.size() != expected.size()) {
			fail(code == Code::TypeMismatch ? Code::ResultArity : code, span, std::format("Expected {} result(s), found {}", expected.size(), actual.size()));
		}
		for (std::size_t i = 0; i < actual.size(); ++i) {
			if (!analyzer.accepts(expected[i], actual[i])) {
				fail(code, span, "Expected " + expected[i].spelling() + ", found " + actual[i].spelling());
			}
		}
	}

	const AddressableStorage &BodyChecker::requireReference (const ExpressionInfo &value, const ResolvedType &target, bool writable, const TokenSpan &span) {
		const AddressableStorage *storage = value.referenceStorage(target, writable);
		if (!storage) {
			const char *requirement = writable ? "A writable reference requires writable storage of exactly " :
			                                     "A read-only reference requires addressable storage of exactly ";
			fail(Code::InvalidStorageReference, span, requirement + target.spelling());
		}
		recordBorrow(*storage, writable);
		return *storage;
	}

	bool BodyChecker::expect (const Expression &node, const ResolvedType &type) {
		const ExpressionInfo actual = scalarInfo(node, &type, {}, pd_default && type.pointerDepth());
		if (actual.fallsThrough) {
			require(actual.types, { type }, node.getSpan());
			if (pd_default && type.pointerDepth()) {
				const auto source = borrowSource(actual, type, node.getSpan());
				if (record && source) di_signature.pointerDefaultSources.emplace(pd_default - callable(context)->parameters.data(), *source);
			}
		}
		return actual.fallsThrough;
	}

	bool BodyChecker::checkReturn (const Expression &node) {
		const Token   *t_contract     = t_deferredBinding ? t_deferredBinding : &context.name;
		const bool     borrowedResult = !t_deferredBinding && returns.size() == 1 && returns.front().borrowDepth();
		const bool     heapReturn     = !t_deferredBinding && di_signature.acceptsHeapArguments && returns.size() == 1 && !borrowedResult;
		const auto    *outer          = std::exchange(heapDestination, heapReturn ? &node : nullptr);
		const auto    *outerReturn    = std::exchange(heapReturnExpression, heapDestination);
		ExpressionInfo ei_result;
		try {
			ei_result = expression(node, &returns, false, {}, nullptr, borrowedResult);
		} catch (const cde::ClothDiagnostic &error) {
			throw IntrinsicDiagnostic(error);
		}
		heapDestination      = outer;
		heapReturnExpression = outerReturn;
		if (!ei_result.fallsThrough) return false;
		if (returns.empty() && !ei_result.types.empty()) {
			fail(Code::ValueInVoid, node.getSpan(), "This callable declares no results", t_contract);
		}
		if (ei_result.types.size() != returns.size()) {
			const Code dc_code = returns.size() == 1 && ei_result.types.empty() ? Code::ReturnType : Code::ResultArity;
			fail(dc_code, node.getSpan(), std::format("Expected {} result(s), found {}", returns.size(), ei_result.types.size()), t_contract);
		}
		const auto *rl_list = dynamic_cast<const ResultListExpression *>(&node);
		for (std::size_t st_slot = 0; st_slot < returns.size(); ++st_slot) {
			if (!analyzer.accepts(returns[st_slot], ei_result.types[st_slot])) {
				if (returns.size() == 1) {
					fail(Code::ReturnType, node.getSpan(), "Expected " + returns.front().spelling() + ", found " + ei_result.types.front().spelling(),
					     t_contract);
				}
				fail(Code::ReturnType, rl_list ? rl_list->values[st_slot]->getSpan() : node.getSpan(),
				     std::format("Expected {} for result {}, found {}", returns[st_slot].spelling(), st_slot + 1, ei_result.types[st_slot].spelling()),
				     t_contract);
			}
		}
		if (borrowedResult) {
			const auto source = borrowSource(ei_result, returns.front(), node.getSpan());
			if (record && source) {
				if (di_signature.borrowResultSource && di_signature.borrowResultSource != source)
					fail(Code::PointerLifetime, node.getSpan(), "Every non-null result must borrow from the same parameter", t_contract);
				di_signature.borrowResultSource = source;
			}
		}
		if (heapReturn) checkHeapReturn(node, ei_result);
		return true;
	}

	void BodyChecker::checkHeapReturn (const Expression &node, const ExpressionInfo &value) {
		// A returned conditional records each arm at its trailing expression.
		if (dynamic_cast<const IfExpression *>(&node)) return;
		if (value.consumedOwner && value.types != returns)
			fail(Code::InvalidHeapOwnership, node.getSpan(), "Moving storage requires the same source and destination type", value.consumedOwner);
		if (record) analyzer.recordHeapReturn(di_signature, node, value);
	}

	void BodyChecker::checkBody (const FunctionBody &body) {
		if (const BlockBody *block = std::get_if<BlockBody>(&body.value)) {
			bool                       fallsThrough = true;
			std::optional<BodyChecker> unreachable;
			for (const StatementPtr &stmt : block->statements) {
				const bool next = onPath(fallsThrough, unreachable).statement(*stmt);
				fallsThrough &= next;
			}
			if (fallsThrough && !returns.empty()) {
				fail(Code::MissingReturn, block->span, "Not every path returns a value", t_deferredBinding ? t_deferredBinding : &context.name);
			}
		} else if (const ExpressionBody *bodyExpr = std::get_if<ExpressionBody>(&body.value)) {
			checkReturn(*bodyExpr->expression);
		} else if (const auto *binding = std::get_if<CInteropBody>(&body.value)) {
			if (di_signature.owner) fail(Code::InvalidCBinding, binding->equals.getSpan(), "Declare a C binding at file scope");
			CInteropSignature signature = checkCInteropBinding(context, *binding, di_signature.parameters, returns);
			if (record) analyzer.program.cInteropSignatures.insert_or_assign(&context, std::move(signature));
		}
	}

	void BodyChecker::check () {
		WriteEffects we_initialization;
		if (context.kind == SymbolKind::Constructor || context.kind == SymbolKind::Field || context.kind == SymbolKind::State ||
		    context.kind == SymbolKind::StateAttachment)
			we_capture = &we_initialization;
		typeBody();
		Analyzer::LifetimeBody body{ .context = &context, .facts = &bf_facts, .receiver = std::nullopt };
		if (owner) {
			body.receiver = Analyzer::LifetimeBody::Receiver{ .type  = rt_attachment ? *rt_attachment : selfType(),
			                                                  .state = owner->kind == SymbolKind::State ? owner : nullptr };
		}
		analyzer.recordLifetimeBody(std::move(body), we_initialization.sharedFields);
	}

	void BodyChecker::inferOperatorResult () {
		record = false;
		typeBody();
	}

	void BodyChecker::typeBody () {
		const DeclarationInfo &info = di_signature;
		if (context.kind == SymbolKind::Constant) {
			const Expression   &initializer = *std::get<const ConstantDeclaration *>(context.declaration)->initializer;
			const ResolvedType &declared    = info.requireValueType();
			// Type-check every arm, then check arithmetic and range bounds on the path evaluateConstant takes.
			numericCheck = NumericCheck::Deferred;
			expect(initializer, declared);
			ConstantValue         value  = evaluateConstant(initializer);
			const ExpressionInfo &result = bf_facts.expressions.at(&initializer);
			if (declared.convertsIntegerToBool(result.types.front()))
				value = NumericConstant{ IntegerConstant{ .magnitude = { result.integerTruth().value() } } };
			analyzer.program.constants.emplace(&context, std::move(value));
			return;
		}
		if (const CallableSignature *signature = callable(context)) {
			if (context.kind == SymbolKind::Constructor) {
				rp_receiverPhase = ReceiverPhase::ConstructorDefault;
			}
			const bool   canAliasArgument = info.acceptsHeapArguments && std::ranges::any_of(info.parameters, &ResolvedType::borrowDepth);
			WriteEffects parameterWrites;
			if (canAliasArgument) {
				for (std::size_t i = 0; i < info.parameters.size(); ++i)
					// Call still required, ignoring result | Im too lazy to rewrite this for the compiler to not bitch about it
					std::ignore = collectArgumentWrites(parameterWrites, info.parameters[i], signature->parameters[i].isMutable(), {});
			}
			for (std::size_t i = 0; i < signature->parameters.size(); ++i) {
				const ParameterDeclaration &param = signature->parameters[i];
				if (param.defaultValue) {
					BodyChecker bc_default = *this;
					bc_default.pd_default  = &param;
					WriteEffects we_effects;
					bc_default.we_capture = &we_effects;
					const bool b_normal   = analyzer.checkDefaultExpression([&] { return bc_default.expect(*param.defaultValue, info.parameters[i]); });
					if (record)
						bf_facts.defaultEffects.insert_or_assign(&param,
						                                         DefaultEffects{ .fallsThrough = b_normal, .mayCallOrMutate = we_effects.sharedFields });
				}
				const ResolvedType &parameter = info.parameters[i];
				const ResolvedType  type      = parameter.reference() ? parameter.element() : parameter;
				Binding            &binding   = bind(param.name, type, param.isMutable());
				if (info.acceptsHeapArguments && !parameter.borrowDepth()) {
					binding.heapAllocation = &param.name;
					// Another argument may already borrow the storage transferred into this parameter.
					if (canAliasArgument) {
						analyzer.borrowedLocals.insert(&param.name);
						if (record && (type.nullable() || type.classReference()) &&
						    std::ranges::any_of(parameterWrites.borrows, [&] (const BorrowWrite &write) { return write.type == type; }))
							bf_facts.aliasedAddressSlots.insert(&param.name);
					}
				}
				if (parameter.reference()) {
					binding.unknownStorage = true;
					binding.storageRegion  = { .depth = type.pointerDepth(), .parameter = &param.name };
					if (record && (type.nullable() || type.classReference() || type.pointerDepth())) bf_facts.aliasedAddressSlots.insert(&param.name);
				}
				if (const std::size_t depth = type.pointerDepth()) {
					for (std::size_t layer = 0; layer < depth; ++layer) binding.pointerRegions.push_back({ .depth = layer, .parameter = &param.name });
				}
				receiveShape(param.name, type, type, param.name.getSpan());
			}
			// Defaults see the incoming pointers. The body can later redirect a mutable by-value copy to callee storage.
			for (auto &binding : scopes.back() | std::views::values)
				if (binding.type && binding.mutableBinding && !binding.unknownStorage && !binding.pointerRegions.empty()) {
					recordPointerValue({ .root = binding.name }, *binding.type, { .regions = binding.pointerRegions });
					binding.pointerRegions.back() = binding.storageRegion;
				}
			if (const auto *cd_constructor = dynamic_cast<const ConstructorDeclaration *>(signature)) {
				rp_receiverPhase = ReceiverPhase::Delegation;
				const Candidate c_primary{ .symbol = analyzer.declarations.at(owner).primaryConstructor, .arguments = analyzer.argumentsOf(selfType()) };
				const ConstructorDelegation &cd_delegation = cd_constructor->delegation;
				const ExpressionInfo         ei_call       = bindCall(cd_delegation.name, cd_delegation.span, cd_delegation.suppliedArguments, { c_primary });
				if (record) {
					bf_facts.expressions[&cd_delegation]      = ei_call;
					di_signature.delegationPreservesOwnership = we_capture && !we_capture->sharedFields && ei_call.fallsThrough &&
					                                            ei_call.omittedParameters.empty();
				}
				// Arguments to primary delegation are evaluated before the new receiver is available.
				if (ei_call.fallsThrough) invalidateShared();
				if (we_capture) we_capture->sharedFields = false;
			}
			rp_receiverPhase = ReceiverPhase::Ready;
			if (const FunctionBody *body = signature->executableBody()) {
				if (info.inferResult) {
					const auto          &inferred  = std::get<ExpressionBody>(body->value);
					const ExpressionInfo ei_result = scalarInfo(*inferred.expression);
					if (!ei_result.fallsThrough || ei_result.types.front() == ResolvedType(KNull))
						fail(Code::InvalidOperatorDeclaration, inferred.expression->getSpan(), "An operator needs an inferable result type", &context.name);
					di_signature.returns     = ei_result.types;
					di_signature.inferResult = false;
				} else {
					checkBody(*body);
				}
			}
			return;
		}
		if (context.kind == SymbolKind::StateInitializer) {
			checkBody(std::get<const StateInitializerDeclaration *>(context.declaration)->body);
			return;
		}
		const ClassDeclaration *cd        = nullptr;
		const EnumDeclaration  *ed        = nullptr;
		const Symbol           *container = context.kind == SymbolKind::Type ? &context : owner;
		if (container && container->kind == SymbolKind::Type) {
			const auto *const td = std::get<const TypeDeclaration *>(container->declaration);
			cd                   = dynamic_cast<const ClassDeclaration *>(td);
			ed                   = dynamic_cast<const EnumDeclaration *>(td);
		}
		if (cd && (context.kind == SymbolKind::Field || context.kind == SymbolKind::Type)) {
			owner = container;
			for (const ClassParameterDeclaration &p : cd->parameters) {
				bind(p.parameter.name, bodyType(p.parameter.type), p.parameter.isMutable());
			}
		}
		if (context.kind == SymbolKind::Type && cd) {
			rp_receiverPhase = ReceiverPhase::Delegation;
			for (std::size_t i = 0; i < cd->parents.size(); ++i) {
				constexpr std::vector<CallArgument> v_noArguments;
				const ResolvedType                 &rt_parent = info.parents[i];
				if (!asClass(rt_parent.declaration) || rt_parent.declaration == &objectRoot()) continue;
				const ClassParentClause         &cp_parent   = cd->parents[i];
				const std::vector<CallArgument> &v_arguments = cp_parent.constructorArguments ? *cp_parent.constructorArguments : v_noArguments;
				ExpressionInfo                   ei_call =
				    invoke(cp_parent.type.getName(), cp_parent.span, v_arguments, analyzer.members(rt_parent, rt_parent.name, SymbolKind::Constructor));
				if (record) bf_facts.parentConstructors.emplace(&cp_parent, std::move(ei_call));
			}
		} else if (context.kind == SymbolKind::Field) {
			if (const auto *const field = std::get_if<const ClassFieldDeclaration *>(&context.declaration)) {
				rp_receiverPhase = ReceiverPhase::FieldInitializer;
				expect(*(*field)->initializer, info.requireValueType());
			} else if (const auto *const fieldDecl = std::get_if<const EnumFieldDeclaration *>(&context.declaration); fieldDecl && (*fieldDecl)->defaultValue) {
				enumValue(**fieldDecl, *(*fieldDecl)->defaultValue, nullptr);
			}
		} else if (context.kind == SymbolKind::EnumCase) {
			const EnumCaseDeclaration &ec = *std::get<const EnumCaseDeclaration *>(context.declaration);
			if (ec.values.size() > ed->fields.size()) {
				fail(Code::InvalidEnumMember, ec.name.getSpan(), "Too many enum payload values");
			}
			if (record) bf_facts.enumPayloads.try_emplace(&context);
			for (std::size_t i = 0; i < ed->fields.size(); ++i) {
				if (i < ec.values.size()) {
					enumValue(ed->fields[i], *ec.values[i], &ec.name);
				} else if (!ed->fields[i].defaultValue) {
					fail(Code::InvalidEnumMember, ec.name.getSpan(), "Missing enum payload value", &ed->fields[i].name);
				}
				if (record) bf_facts.enumPayloads[&context].push_back((i < ec.values.size() ? ec.values[i] : ed->fields[i].defaultValue).get());
			}
		} else if (const StateSelectionDeclaration *ss_state = stateSelection(context); ss_state && ss_state->initial) {
			statePayload(ss_state->initial->payload, info.requireValueType(), ss_state->initial->span, context.name);
		}
	}

	BodyChecker BodyChecker::makeProbe (ExpressionFacts *constants) const {
		// A probe has its own flow. Callers can supply scratch expression facts for constant evaluation.
		BodyChecker probe       = *this;
		probe.record            = false;
		probe.we_capture        = nullptr;
		probe.ef_probeConstants = constants;
		return probe;
	}

	BodyChecker &BodyChecker::onPath (const bool reachable, std::optional<BodyChecker> &unreachable) {
		if (reachable) return *this;
		// Keep checking later source without letting its writes or jumps escape an exited path.
		if (!unreachable) {
			unreachable.emplace(*this);
			unreachable->we_capture = nullptr;
		}
		return *unreachable;
	}

	void BodyChecker::leaveScope () {
		if (const std::map<std::string, Binding> &m_locals = scopes.back(); !m_locals.empty()) {
			const auto leaves = [&] (const Token *root) {
				if (!root) return false;
				const auto found = m_locals.find(root->getNameKey());
				return found != m_locals.end() && found->second.name == root;
			};
			const std::function forget = [&] (Narrowing &facts) {
				for (auto it = facts.begin(); it != facts.end();) {
					BorrowTarget &target = it->second.pointerTarget;
					if (leaves(target.slot)) target.slot = nullptr;
					if (leaves(it->first.root) || leaves(target.aggregateRoot) || (it->first.fact == PlaceFact::PointerTarget && target == BorrowTarget{}))
						it = facts.erase(it);
					else
						++it;
				}
			};
			forget(fs_flow.narrowed);
			for (JumpPaths *jp_edges : { &fs_flow.exits.breaks, &fs_flow.exits.continues })
				for (auto &val : *jp_edges | std::views::values) forget(val);
		}
		scopes.pop_back();
	}

	ExpressionInfo BodyChecker::block (const std::vector<StatementPtr> &statements, const ResultTypes *expected, const bool value,
	                                   const std::optional<FloatContext> &floats, const ResolvedType *broadcast, bool allowPointer) {
		scopes.emplace_back();

		struct ScopeExit {
			BodyChecker &checker;

			~ScopeExit () {
				checker.leaveScope();
			}
		} const scopeExit{ *this };

		ExpressionInfo             result = {};
		std::optional<BodyChecker> unreachable;
		for (const StatementPtr &stmt : statements) {
			if (!result.fallsThrough) {
				onPath(false, unreachable).statement(*stmt);
				continue;
			}
			if (value && &stmt == &statements.back()) {
				if (const auto *last = dynamic_cast<const ExpressionStatement *>(stmt.get())) {
					const Exits ex_incoming = std::exchange(fs_flow.exits, {});
					result                  = expression(*last->expression, expected, false, floats, broadcast, allowPointer);
					// Resolve a conditional arm's text while its immutable locals are still in scope.
					const ExpressionFacts *facts = record ? &bf_facts.expressions : ef_probeConstants;
					if (facts && !result.knownText && result.resultKind() == ResultKind::Single && result.types.front() == ResolvedType(KString)) {
						if (auto text = constantText(*last->expression, *facts)) result.knownText = std::make_shared<const std::string>(std::move(*text));
					}
					if (!result.borrow.absent() && !result.borrow.regions.back().outlives({ .depth = scopes.size() - 1 }))
						fail(Code::PointerLifetime, last->getSpan(), "The borrowed storage must outlive this branch");
					finishStatement(*last, result.fallsThrough, ex_incoming);
					continue;
				}
			}
			const bool next = statement(*stmt);
			result.fallsThrough &= next;
		}
		return result;
	}

	void BodyChecker::checkReturnContext (const ReturnStatement &statement) const {
		if (t_deferredBinding) return;
		if (pd_default)
			fail(Code::InvalidParameterDefault, statement.span, std::format("'{}' cannot leave a parameter default", toString(KReturn)), &pd_default->name);
		if (rp_receiverPhase != ReceiverPhase::Ready || stateSelection(context))
			fail(Code::PartialClassInstance, statement.span, std::format("'{}' cannot leave class initialization", toString(KReturn)));
	}

	bool BodyChecker::checkStatement (const Statement &node) {
		if (const auto *s = dynamic_cast<const ExpressionStatement *>(&node)) {
			return expression(*s->expression, nullptr, true).fallsThrough;
		}
		if (const auto *s = dynamic_cast<const ReturnStatement *>(&node)) {
			checkReturnContext(*s);
			if (!s->value && !returns.empty()) {
				fail(Code::ReturnValueRequired, s->span, "A return value is required", t_deferredBinding);
			}
			if (s->value) {
				if (checkReturn(*s->value)) fs_flow.exits.returned = true;
			} else
				fs_flow.exits.returned = true;
			return false;
		}
		if (const auto *binding = dynamic_cast<const BindingDeclaration *>(&node)) return checkBinding(*binding);
		if (const auto *group = dynamic_cast<const BindingGroupDeclaration *>(&node)) return checkBindingGroup(*group);
		if (const auto *assignment = dynamic_cast<const AssignmentStatement *>(&node)) return checkAssignment(*assignment);
		if (const auto *s = dynamic_cast<const MultiAssignmentStatement *>(&node)) {
			return receive(s->targets, *s->value, nullptr);
		}
		if (const auto *update = dynamic_cast<const UpdateStatement *>(&node)) return checkUpdate(*update);
		if (const auto *s = dynamic_cast<const ElementAssignmentStatement *>(&node)) {
			return writeMember(node, s->target, s->op, s->value, s->compound);
		}
		if (const auto *s = dynamic_cast<const StorageWriteStatement *>(&node)) {
			return writeMember(node, s->target, s->op, s->value, s->compound);
		}
		if (const auto *s = dynamic_cast<const LoopJumpStatement *>(&node)) {
			if (!lt_loop) fail(Code::InvalidLoopJump, s->getSpan(), "Loop jump outside a loop");
			(s->isContinue() ? fs_flow.exits.continues : fs_flow.exits.breaks).emplace(lt_loop, fs_flow.narrowed);
			if (record) bf_facts.jumpTargets.insert_or_assign(s, lt_loop);
			return false;
		}
		if (const auto *ls_loop = dynamic_cast<const LoopStatement *>(&node)) {
			return loop(*ls_loop);
		}
		fail(Code::INTERNAL, node.getSpan(), "Unrecognized statement in semantic analysis");
		return true;
	}
}
