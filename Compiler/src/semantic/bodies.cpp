// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/Bindings.rst

#include <algorithm>
#include <compare>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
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
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statement.hpp>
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
#include <semantic/symbol_table.hpp>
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

				std::partial_ordering compareNumbers (const NumericConstant &left, const NumericConstant &right) {
						if (const auto *integer = std::get_if<IntegerConstant>(&left)) return compareIntegers(*integer, std::get<IntegerConstant>(right)) <=> 0;
						return std::get<double>(left) <=> std::get<double>(right);
				}
		}

		BodyChecker::BodyChecker (Analyzer &analyzer, const Symbol &context, BodyFacts &facts, const Substitutions &arguments, DeclarationInfo &signature,
		                          const ResolvedType *attachment, const unsigned operatorWidth) :
		    analyzer(analyzer),
		    context(context),
		    bf_facts(facts),
		    m_arguments(arguments),
		    di_signature(signature),
		    owner(analyzer.declarations.at(&context).owner),
		    rt_attachment(attachment),
		    u_operatorWidth(operatorWidth),
		    returns(signature.returns) {
				for (ResolvedType &rt_result : returns)
						if (rt_result.parameter) rt_result = analyzer.boundShape(rt_result);
				while (owner && owner->kind != SymbolKind::Type && owner->kind != SymbolKind::State) {
						owner = analyzer.declarations.at(owner).owner;
				}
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

		void BodyChecker::remember (const Token &use, const Token &declaration) const {
				if (record) {
						bf_facts.references[&use] = &declaration;
				}
		}

		void duplicateBinding (const Token &name, const Token &previous) {
				throw cde::ClothDiagnostic(Code::DuplicateBinding, std::format("Binding '{}' is already declared in this scope", name.getLexeme()),
				                           { { .span = previous.getSpan(), .text = "first declared here" },
				                             { .span = name.getSpan(), .text = "declared again here" } });
		}

		void BodyChecker::checkBindingName (const Token &name) const {
				if (const auto it_bound = scopes.back().find(name.getNameKey()); it_bound != scopes.back().end()) duplicateBinding(name, *it_bound->second.name);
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
				} else if (const auto *provider = dynamic_cast<const ProviderAccessExpression *>(&operand)) {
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
				} else if (!dynamic_cast<const NumberLiteral *>(&operand) && !dynamic_cast<const BooleanLiteral *>(&operand))
						fail(Code::InvalidBindingConstraint, operand.getSpan(), "A constraint endpoint must be a compile-time numeric constant");
		}

		void BodyChecker::checkBindingConstraint (const BindingDeclaration &declaration, const std::optional<ResolvedType> &type) {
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
				ExpressionFacts &facts     = record ? bf_facts.expressions : scratch;
				facts.insert_or_assign(range, bounds.rangeValue(*range, &*type, Code::InvalidBindingConstraint));
				for (const Expression *operand : constants) {
						const auto it = facts.find(operand);
						if (it == facts.end() || std::holds_alternative<std::monostate>(it->second.numericConstant))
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
				fs_flow.narrowed.insert_or_assign({ .root = &declaration, .fact = PlaceFact::ConstrainedValue },
				                                  FlowFact{ .type = bf_facts.localTypes.at(&declaration), .number = value });
		}

		Binding &BodyChecker::bind (const Token &name, std::optional<ResolvedType> type, const bool mutableBinding, const bool deferred) {
				if (type && type->parameter) type = analyzer.boundShape(*type);
				const auto [fst, snd] = scopes.back().emplace(
				    name.getNameKey(),
				    Binding{
				        .type = std::move(type), .name = &name, .mutableBinding = mutableBinding, .deferred = deferred, .storageRegion = { .depth = scopes.size() } });
				if (!snd) {
						duplicateBinding(name, *fst->second.name);
				}
				if (record && fst->second.type) bf_facts.localTypes[&name] = *fst->second.type;
				return fst->second;
		}

		void BodyChecker::bindDeferred (const Token &name, std::optional<ResolvedType> type, const bool mutableBinding, DeferredBinding result,
		                                const std::shared_ptr<const WriteEffects> &presenceWrites) {
				Binding &b_binding       = bind(name, std::move(type), mutableBinding, true);
				b_binding.effects        = we_deferred;
				b_binding.presenceWrites = presenceWrites;
				if (record) bf_facts.deferredBindings.insert_or_assign(&name, result);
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
				if (owner->kind == SymbolKind::State) {
						const DeclarationInfo &state = analyzer.declarations.at(owner);
						return analyzer.substitute(state.owner ? analyzer.ownerType(*state.owner) : state.parents.front(), m_arguments);
				}
				return analyzer.substitute(analyzer.ownerType(*owner), m_arguments);
		}

		ResolvedType BodyChecker::bodyType (const TypeReference &reference, const bool allowOpen) const {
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
				ExpressionInfo ei_result;
				try {
						ei_result = expression(node, &returns, false, {}, nullptr, borrowedResult);
				} catch (const cde::ClothDiagnostic &error) {
						throw IntrinsicDiagnostic(error);
				}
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
				return true;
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
						if (const auto name = binding->symbolName()) {
								constexpr std::string_view letters = "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
								if (name->empty() || letters.find(name->front()) == letters.npos ||
								    name->find_first_not_of("_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != name->npos)
										fail(Code::InvalidCBinding, binding->implementation.getSpan(), "Expected a C function identifier");
						}
						const auto &parameters = callable(context)->parameters;
						if (typeParameters(context) || std::ranges::any_of(parameters, [] (const auto &p) { return p.defaultValue != nullptr; }))
								fail(Code::InvalidCBinding, context.name.getSpan(), "A C binding requires a concrete function with required parameters");
						const auto supported = [] (const ResolvedType &type) {
								if (type.parameter) return false;
								if (type.floating()) return type.width == 32 || type.width == 64;
								const bool fixedWidth = type.width == 8 || type.width == 16 || type.width == 32 || type.width == 64;
								return type == ResolvedType(KBoolean) || type == ResolvedType(KUsize) || (fixedWidth && type.integer());
						};
						for (std::size_t i = 0; i < parameters.size(); ++i) {
								const auto &type = di_signature.parameters[i];
								if (supported(type)) continue;
								if (!type.byteBuffer() || parameters[i].isMutable())
										fail(Code::InvalidCBinding, parameters[i].span,
										     "C parameters require a supported scalar or a read-only byte buffer declared 'final unsigned int<8>[]'");
						}
						if (returns.size() > 1 || !std::ranges::all_of(returns, supported))
								fail(Code::InvalidCBinding, context.name.getSpan(), "A C binding returns one supported scalar or void");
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
				if (const CallableSignature *signature = callable(context)) {
						if (context.kind == SymbolKind::Constructor) {
								rp_receiverPhase = ReceiverPhase::ConstructorDefault;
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
								if (parameter.reference()) {
										binding.unknownStorage = true;
										binding.storageRegion  = { .depth = type.pointerDepth(), .parameter = &param.name };
										if (record && ((type.nullable() ? type.element() : type).classReference() || type.pointerDepth()))
												bf_facts.aliasedAddressSlots.insert(&param.name);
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

		ExpressionInfo BodyChecker::condition (const IfExpression &node, const ResultTypes *expected, const bool discard, FloatContext floats,
		                                       const ResolvedType *broadcast, bool allowPointer) {
				std::optional<ResultTypes>                              opt_common, shapes;
				std::optional<std::vector<std::optional<ResolvedType>>> opt_metadata;
				std::optional<Narrowing>                                opt_joined;
				Exits                                                   exits;
				PointerBorrow                                           borrow;
				const std::function branch = [&] (const std::vector<StatementPtr> &statements, const TokenSpan &span, const bool reachable) {
						BodyChecker bc_branch   = *this;
						bc_branch.fs_flow.exits = {};
						if (!reachable) bc_branch.we_capture = nullptr;
						const ExpressionInfo ei_result = bc_branch.block(statements, expected, !discard, floats, broadcast, allowPointer);
						if (reachable) {
								mergeExits(exits, bc_branch.fs_flow.exits);
								if (ei_result.fallsThrough) {
										join(opt_joined, bc_branch.fs_flow.narrowed);
										joinBranchBorrow(borrow, ei_result.borrow, { .depth = scopes.size() }, span);
										if (!opt_metadata) {
												opt_metadata.emplace();
												for (std::size_t i = 0; i < ei_result.types.size(); ++i) opt_metadata->push_back(ei_result.representedAt(i));
										} else if (opt_metadata->size() == ei_result.types.size()) {
												for (std::size_t i = 0; i < opt_metadata->size(); ++i)
														if ((*opt_metadata)[i] != ei_result.representedAt(i)) (*opt_metadata)[i].reset();
										}
										const ResultTypes &next = ei_result.arrayShapes.empty() ? ei_result.types : ei_result.arrayShapes;
										if (!shapes)
												shapes = next;
										else if (shapes->size() == next.size())
												for (std::size_t i = 0; i < next.size(); ++i) (*shapes)[i] = commonShape((*shapes)[i], next[i]);
								}
						}
						if (!ei_result.fallsThrough || discard) return;
						if (statements.empty() || !dynamic_cast<const ExpressionStatement *>(statements.back().get())) {
								fail(Code::MissingBranchValue, span, "Conditional branch needs a value");
						}
						for (std::size_t st_slot = 0; st_slot < ei_result.types.size(); ++st_slot) {
								const ResolvedType *rt_slot = expected && st_slot < expected->size() && !(*expected)[st_slot].name.empty() ? &(*expected)[st_slot] : broadcast;
								if (!rt_slot || !containsNullability(*rt_slot)) checkInferredBinding(ei_result.types[st_slot], statements.back()->getSpan());
						}
						if (!opt_common) {
								opt_common = ei_result.types;
								return;
						}
						const ResultTypes &v_next  = ei_result.types;
						const TokenSpan    ts_tail = statements.back()->getSpan();
						if (v_next.size() != opt_common->size()) {
								const Code dc_code = v_next.size() > 1 || opt_common->size() > 1 ? Code::BranchResultArity : Code::BranchTypeMismatch;
								fail(dc_code, ts_tail, std::format("Conditional branches produce {} and {} results", opt_common->size(), v_next.size()));
						}
						for (std::size_t st_slot = 0; st_slot < v_next.size(); ++st_slot) {
								ResolvedType &rt_common = (*opt_common)[st_slot];
								if (v_next[st_slot] == rt_common) continue;
								const ResolvedType *rt_slot = broadcast && v_next.size() == 1        ? broadcast :
								                              expected && st_slot < expected->size() ? &(*expected)[st_slot] :
								                                                                       nullptr;
								if (rt_slot &&
								    (rt_slot->nullable() || rt_slot->pointerDepth() || rt_slot->array() || *rt_slot == ResolvedType(KBoolean) ||
								     asClass(rt_slot->declaration) || asInterface(rt_slot->declaration)) &&
								    analyzer.accepts(*rt_slot, rt_common) && analyzer.accepts(*rt_slot, v_next[st_slot])) {
										rt_common = *rt_slot;
								} else {
										fail(Code::BranchTypeMismatch, ts_tail,
										     std::format("Conditional result {} has types {} and {}", st_slot + 1, rt_common.spelling(), v_next[st_slot].spelling()));
								}
						}
				};
				bool b_remaining = true;
				for (const auto &[condition, statements, span] : node.branches) {
						BodyChecker bc_test   = *this;
						bc_test.fs_flow.exits = {};
						if (!b_remaining) bc_test.we_capture = nullptr;
						const auto [yes, no] = bc_test.test(*condition);
						if (b_remaining) mergeExits(exits, bc_test.fs_flow.exits);
						fs_flow.narrowed = yes.facts;
						branch(statements, span, b_remaining && yes.reachable);
						fs_flow.narrowed = no.facts;
						b_remaining &= no.reachable;
				}
				if (node.otherwise) {
						branch(node.otherwise->statements, node.otherwise->span, b_remaining);
				} else if (!discard && (b_remaining || opt_joined)) {
						fail(Code::MissingElse, node.getSpan(), std::format("A conditional value requires {}", toString(KElse)));
				} else if (b_remaining) {
						join(opt_joined, fs_flow.narrowed);
				}
				mergeExits(fs_flow.exits, exits);
				if (!opt_joined) return ExpressionInfo::never();
				fs_flow.narrowed = std::move(*opt_joined);
				if (shapes && !std::ranges::any_of(*shapes, hasArrayShape)) shapes.reset();
				ExpressionInfo ei_joined{ .types = opt_common.value_or(ResultTypes{}), .arrayShapes = shapes.value_or(ResultTypes{}) };
				if (ei_joined.types.size() == 1 && ei_joined.types.front().borrowDepth()) {
						// A branch-local alias may name a cell that outlives the branch. Only the enclosing storage remains visible here.
						if (borrow.target.slot && !storageBinding(borrow.target.slot)) borrow.target.slot = nullptr;
						borrow.regions.resize(ei_joined.types.front().borrowDepth());
						ei_joined.borrow = std::move(borrow);
				}
				// Box on the selected arm while its binding and constraint are still known.
				for (std::size_t i = 0; i < ei_joined.types.size(); ++i) {
						const ResolvedType *target = broadcast && ei_joined.types.size() == 1 ? broadcast : expected && i < expected->size() ? &(*expected)[i] : nullptr;
						ResolvedType       &common = ei_joined.types[i];
						const auto          scalar = common.nullable() ? common.element() : common;
						if ((scalar.integer() || scalar.floating()) && target && analyzer.program.isNumber(target->nullable() ? target->element() : *target) &&
						    analyzer.accepts(*target, common))
								common = *target;
				}
				if (record && opt_metadata && std::ranges::any_of(*opt_metadata, &std::optional<ResolvedType>::has_value)) {
						if (opt_metadata->size() == 1)
								ei_joined.representedType = opt_metadata->front();
						else
								ei_joined.representedResults = std::move(*opt_metadata);
				}
				return ei_joined;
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
				if (const auto *s = dynamic_cast<const BindingDeclaration *>(&node)) {
						std::optional<ResolvedType> annotation;
						if (s->type) {
								annotation = bodyType(*s->type);
						}
						if (!s->options.empty()) checkBindingConstraint(*s, annotation);
						if (const auto *fb_block = dynamic_cast<const FunctionBlockExpression *>(s->initializer.get())) {
								if (annotation && (annotation->reference() || annotation->pointerDepth()))
										fail(Code::PointerLifetime, s->getSpan(), "A local address requires an eager initializer");
								expression(*s->initializer);
								bindDeferred(s->name, annotation, s->isMutable, { .block = fb_block, .resultIndex = 0 }, deferredPresenceWrites(*fb_block));
								return true;
						}
						if (s->type && annotation == ResolvedType(KVoid)) fail(Code::VoidType, s->type->getSpan(), "A binding requires a value type");
						b_constraintCandidate = !s->options.empty();
						const bool alias      = annotation && annotation->reference();
						if (alias) annotation = annotation->element();
						const ExpressionInfo              ei_value   = scalarInfo(*s->initializer, annotation ? &*annotation : nullptr, {}, true);
						const std::optional<ResolvedType> opt_actual = ei_value.fallsThrough ? std::optional{ ei_value.types.front() } : std::nullopt;
						if (annotation && opt_actual) {
								if (alias)
										requireReference(ei_value, *annotation, s->isMutable, s->initializer->getSpan());
								else
										require({ *opt_actual }, { *annotation }, s->initializer->getSpan());
						}
						if (!annotation && opt_actual) checkInferredBinding(*opt_actual, s->initializer->getSpan());
						Binding &bound    = bind(s->name, annotation ? annotation : opt_actual, s->isMutable);
						bound.constrained = !s->options.empty();
						if (alias && ei_value.storage) {
								bound.storageRegion  = ei_value.storage->region;
								bound.alias          = ei_value.storage->target;
								bound.unknownStorage = !bound.alias.slot;
								if (record && annotation && ((annotation->nullable() ? annotation->element() : *annotation).classReference() || annotation->pointerDepth()))
										bf_facts.aliasedAddressSlots.insert(&s->name);
						}
						if (bound.type && bound.type->pointerDepth()) {
								const ResolvedType &type = *bound.type;
								bound.pointerRegions     = alias ? ei_value.slotRegions() : ei_value.borrow.regions;
								// A null or noncontinuing initializer supplies no target. Later writes still have to meet the local's lifetime.
								if (bound.pointerRegions.empty() || bound.pointerRegions.back().absent())
										bound.pointerRegions.assign(type.pointerDepth(), bound.storageRegion);
								else if (!alias && s->isMutable)
										bound.pointerRegions.back() = bound.storageRegion;
								if (opt_actual) {
										checkPointerStore(bound.pointerRegions, ei_value.borrow.regions, *s->initializer);
										recordPointerValue({ .root = bound.storageRoot() }, type, ei_value.borrow);
								}
						}
						if (opt_actual && !s->options.empty()) checkConstraintWrite(s->name, s->name, ei_value.numericConstant, s->initializer->getSpan());
						if (opt_actual) receiveShape(s->name, annotation ? *annotation : *opt_actual, shapeOf(*s->initializer, *opt_actual), s->initializer->getSpan());
						if (ei_value.representedType)
								fs_flow.narrowed.insert_or_assign({ .root = &s->name, .path = {}, .fact = PlaceFact::RepresentedType },
								                                  FlowFact{ .type = *ei_value.representedType });
						if (annotation) setPresence({ .root = bound.storageRoot() }, *annotation, opt_actual);
						return opt_actual.has_value();
				}
				if (const auto *s = dynamic_cast<const BindingGroupDeclaration *>(&node)) {
						for (const auto &type : s->types)
								if (type.isReference() || type.getPointerDepth()) fail(Code::InvalidStorageReference, type.getSpan(), "Bind one storage address at a time");
						return receive(s->targets, *s->initializer, &s->types, s->isMutable);
				}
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
