// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Calls.rst
// See Documentation/language/types/Generics.rst

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>
#include <semantic/overload_resolution.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	bool contextualFailure (const cde::ClothDiagnostic &error) {
		if (dynamic_cast<const ResultInferenceDiagnostic *>(&error)) return true;
		if (dynamic_cast<const IntrinsicDiagnostic *>(&error)) return false;
		switch (error.getCode()) {
			case Code::TypeMismatch:
			case Code::IntegerRange:
			case Code::FloatRange:
			case Code::IntegerDivisionOverflow:
			case Code::ShiftCountOutOfRange:
			case Code::NegativeExponent:
			case Code::InvalidCast:
			case Code::UnaryOperand:
			case Code::BinaryOperands:
			case Code::MixedIntegers:
			case Code::IncomparableTypes:
			case Code::InvalidArray:
			case Code::InvalidIndex:
			case Code::InvalidStructLiteral:
			case Code::InvalidStructField:
			case Code::InvalidRangeValue:
			case Code::InvalidRangeMembership:
			case Code::InvalidNullableType:
			case Code::ExplicitNullableType:
			case Code::MissingElse:
			case Code::NonBooleanCondition:
			case Code::MissingBranchValue:
			case Code::BranchTypeMismatch:
			case Code::BranchResultArity:
			case Code::VoidValue:
				return true;
			default:
				return false;
		}
	}

	bool acceptsTypeArgumentCount (const TypeParameterList *parameters, std::size_t count) {
		return parameters && count <= parameters->parameters.size() &&
		       std::ranges::all_of(parameters->parameters | std::views::drop(count),
		                           [] (const TypeParameterDeclaration &parameter) { return parameter.defaultType.has_value(); });
	}

	void rejectTypeArgumentCount (const TypeArgumentList &arguments, const Symbol &declaration, const bool generic) {
		if (arguments.arguments.empty() && !generic)
			fail(Code::InvalidGenericArgument, arguments.getSpan(), "This declaration has no type parameters", &declaration.name);
		fail(Code::GenericArity, arguments.getSpan(), "No overload accepts this number of type arguments", &declaration.name);
	}

	namespace {
		struct BindingProblem {
			TokenSpan                   span;
			std::string                 message;
			const Token                *declaration;
			const ParameterDeclaration *arrayParameter = nullptr;
		};

		using PlacementResult = std::variant<ArgumentPlacement, BindingProblem>;

		PlacementResult placeArguments (const std::vector<CallArgument> &arguments, const Symbol &symbol, const TokenSpan &span, bool collect) {
			const std::vector<ParameterDeclaration> &v_parameters = callable(symbol)->parameters;
			ArgumentPlacement                        ap_placement{ .destinations = std::vector<std::size_t>(arguments.size()), .omitted = {} };
			std::vector<const Token *>               v_labels(v_parameters.size());
			std::size_t                              st_positional = 0;
			for (std::size_t st_source = 0; st_source < arguments.size(); ++st_source) {
				const std::optional<Token> &opt_label = arguments[st_source].label;
				if (!opt_label) {
					++st_positional;
					continue;
				}
				const auto it_parameter = std::ranges::find_if(v_parameters, [&] (const ParameterDeclaration &parameter) {
					return parameter.name.getNameKey() == opt_label->getNameKey();
				});
				if (it_parameter == v_parameters.end()) {
					return BindingProblem{ .span        = opt_label->getSpan(),
					                       .message     = "Unknown argument label '" + opt_label->getLexeme() + "'",
					                       .declaration = &symbol.name };
				}
				const std::size_t st_slot            = static_cast<std::size_t>(it_parameter - v_parameters.begin());
				ap_placement.destinations[st_source] = st_slot;
				v_labels[st_slot]                    = &*opt_label;
			}
			std::size_t st_required = 0;
			for (std::size_t st_slot = 0; st_slot < v_parameters.size(); ++st_slot) {
				if (!v_labels[st_slot] && !v_parameters[st_slot].isOptional() && !(collect && st_slot + 1 == v_parameters.size())) {
					++st_required;
				}
			}
			std::size_t st_next = 0;
			const auto  surplus = [&] (BindingProblem problem) {
				for (std::size_t i = 0; i < st_next; ++i) {
					const auto  slot      = ap_placement.destinations[i];
					const auto &parameter = v_parameters[slot];
					if (parameter.type.ellipsis() && slot + 1 < v_parameters.size() && !dynamic_cast<const ArrayLiteral *>(arguments[i].expression.get())) {
						problem.arrayParameter = &parameter;
						break;
					}
				}
				return problem;
			};
			for (std::size_t st_slot = 0; st_slot < v_parameters.size(); ++st_slot) {
				const ParameterDeclaration &pd_parameter = v_parameters[st_slot];
				const Token                *t_label      = v_labels[st_slot];
				if (collect && st_slot + 1 == v_parameters.size() && !t_label) {
					const auto count = st_positional - st_next;
					if (count == 0 && pd_parameter.isOptional()) {
						ap_placement.omitted.push_back(st_slot);
					} else {
						ap_placement.collection = { st_next, count, st_slot };
						std::fill_n(ap_placement.destinations.begin() + st_next, count, st_slot);
					}
					st_next = st_positional;
					break;
				}
				// A named optional prefix is already bound. The remaining positionals can fill the trailing collection.
				if (collect && t_label && pd_parameter.isOptional()) continue;
				if (!pd_parameter.isOptional() && !t_label) {
					--st_required;
				}
				if (st_next < st_positional && (!pd_parameter.isOptional() || st_positional - st_next > st_required)) {
					if (t_label) {
						return surplus({ .span        = t_label->getSpan(),
						                 .message     = "Parameter '" + t_label->getLexeme() + "' is supplied twice",
						                 .declaration = &pd_parameter.name });
					}
					ap_placement.destinations[st_next++] = st_slot;
				} else if (!t_label) {
					if (!pd_parameter.isOptional()) {
						return BindingProblem{ .span        = span,
						                       .message     = "Missing required argument '" + pd_parameter.name.getLexeme() + "'",
						                       .declaration = &pd_parameter.name };
					}
					ap_placement.omitted.push_back(st_slot);
				}
			}
			if (st_next < st_positional) {
				return surplus({ .span = arguments[st_next].getSpan(), .message = "Too many positional arguments", .declaration = &symbol.name });
			}
			return ap_placement;
		}

		using InferenceSlots = std::set<const TypeParameterDeclaration *>;
		using EvidenceSpans  = std::map<const TypeParameterDeclaration *, TokenSpan>;

		enum class InferenceTier { Typed, TypedArray, Literal, Result, DefaultedCall };

		struct Inference {
			const Analyzer &analyzer;
			Substitutions  &arguments;
			EvidenceSpans   spans;
			bool            report;

			// A literal fixes the family, but a compatible result context can still choose the width.
			// Only parameters left open by explicit and typed arguments reach this step.
			Substitutions deferLiteralWidths (const InferenceSlots &slots) {
				using Kind = NumericWidthBound::Kind;
				Substitutions defaults;
				for (const auto *parameter : slots) {
					const auto found = arguments.find(parameter);
					if (found == arguments.end()) continue;
					const auto *bound = analyzer.widthBound(*parameter);
					if (!bound || found->second != ResolvedType(bound->kind == Kind::Float ? KFloat : KInteger)) continue;
					if (bound->kind == Kind::UnsignedInteger) found->second = ResolvedType(std::string(unsignedIntegerSpelling()));
					defaults.insert(arguments.extract(found));
				}
				return defaults;
			}

			bool collect (const ResolvedType &pattern, ResolvedType actual, const InferenceSlots &slots, const TokenSpan &use,
			              std::set<std::pair<ResolvedType, ResolvedType>> &seen, InferenceTier tier) {
				if (!pattern.dependent() || actual.name == toString(KNull) || !seen.emplace(pattern, actual).second) return true;
				const bool fromResult = tier == InferenceTier::Result;
				for (const TypeSuffix &suffix : std::views::reverse(pattern.suffixes)) {
					if (std::holds_alternative<NullableSuffix>(suffix)) {
						if (actual.nullable())
							actual = actual.element();
						else if (fromResult)
							return true;
					} else {
						if (!actual.array()) return true;
						actual = actual.element();
					}
				}
				if (pattern.parameter) {
					if (!slots.contains(pattern.parameter)) return true;
					const auto [fst, snd] = arguments.emplace(pattern.parameter, actual);
					if (snd) spans.emplace(pattern.parameter, use);
					if (snd || fst->second == actual) return true;
					if (report) {
						const Token               &t_parameter = pattern.parameter->name;
						const cde::ClothDiagnostic error(Code::GenericInferenceFailed, "Conflicting types for '" + t_parameter.getLexeme() + "'",
						                                 { { .span = spans.at(pattern.parameter), .text = "infers " + fst->second.spelling() },
						                                   { .span = use, .text = "infers " + actual.spelling() },
						                                   { .span = t_parameter.getSpan(), .text = "type parameter declared here" } });
						if (fromResult || tier == InferenceTier::DefaultedCall) throw ResultInferenceDiagnostic(error);
						throw error;
					}
					return false;
				}
				if (pattern.arguments().empty() || !actual.suffixes.empty()) return true;
				if (fromResult && pattern.declaration && actual.declaration && pattern.declaration != actual.declaration) {
					ResolvedType source = pattern;
					source.suffixes.clear();
					for (const auto &view : analyzer.applicationsOf(source, *actual.declaration))
						if (!collect(view, actual, slots, use, seen, tier)) return false;
					return true;
				}
				const auto match = [&] (const ResolvedType &view) {
					const auto &patternArguments = pattern.arguments();
					const auto &viewArguments    = view.arguments();
					for (std::size_t slot = 0; slot < patternArguments.size(); ++slot) {
						if (!collect(patternArguments[slot], viewArguments[slot], slots, use, seen, tier)) return false;
					}
					return true;
				};
				if (pattern.declaration) return std::ranges::all_of(analyzer.applicationsOf(actual, *pattern.declaration), match);
				return actual.name != pattern.name || actual.arguments().size() != pattern.arguments().size() || match(actual);
			}
		};

		struct PlacedCandidate {
			const Candidate         *candidate;
			ArgumentPlacement        placement;
			const TypeParameterList *parameters;
		};

		// Collapse the same consecutive positional arguments in the call, types, slots and probe results.
		template <typename T> std::vector<T> groupTail (const std::vector<T> &written, const ArgumentPlacement::Collection &tail, T array) {
			const auto     first = written.begin() + tail.first;
			std::vector<T> grouped(written.begin(), first);
			grouped.push_back(std::move(array));
			grouped.insert(grouped.end(), first + tail.count, written.end());
			return grouped;
		}

		void groupCall (CallMatch &match, const std::vector<CallArgument> &written, ResolvedType arrayType, const TokenSpan &callSpan) {
			const auto                &tail = *match.placement.collection;
			std::vector<ExpressionPtr> elements;
			for (std::size_t i = tail.first; i < tail.first + tail.count; ++i) {
				const auto &value = written[i].expression;
				elements.push_back(tail.formatConsoleText ? std::make_shared<ConsoleTextArgument>(match.candidate->symbol->name, value) : value);
			}
			const auto   span = elements.empty() ? callSpan : TokenSpan::spanThrough(elements.front()->getSpan(), elements.back()->getSpan());
			CallArgument array{ .expression = std::make_shared<ArrayLiteral>(std::move(elements), span) };
			match.groupedArguments       = std::make_shared<const std::vector<CallArgument>>(groupTail(written, tail, std::move(array)));
			match.parameters             = groupTail(match.parameters, tail, std::move(arrayType));
			match.placement.destinations = groupTail(match.placement.destinations, tail, tail.parameter);
		}

		void rememberVariadicFailure (std::optional<cde::ClothDiagnostic> &failure, const CallMatch &match, const std::vector<CallArgument> &written,
		                              const cde::ClothDiagnostic &error) {
			const auto &parameters = callable(*match.candidate->symbol)->parameters;
			if (std::ranges::none_of(parameters, [] (const auto &p) { return p.type.ellipsis().has_value(); })) return;
			const auto &tail = match.placement.collection;
			// For a single bracketed argument, the direct array diagnostic already points inside the brackets.
			if (failure && (!tail || (tail->count == 1 && dynamic_cast<const ArrayLiteral *>(written[tail->first].expression.get())))) return;
			auto       labels = error.getSourceLabels();
			const auto where  = tail ? *parameters[tail->parameter].type.ellipsis() : match.candidate->symbol->name.getSpan();
			labels.push_back({ .span = where, .text = tail ? "variadic elements collected here" : "callable declared here" });
			failure.emplace(error.getCode(), error.getMessage(), std::move(labels), error.getGuidance());
		}

		struct ArgumentEvidence {
			TokenSpan                   use;
			std::optional<ResolvedType> type;
			InferenceTier               tier = InferenceTier::Typed;
		};

		bool mentionsParameter (const ResolvedType &type, const TypeParameterDeclaration &parameter) {
			return type.parameter == &parameter ||
			       std::ranges::any_of(type.arguments(), [&] (const ResolvedType &argument) { return mentionsParameter(argument, parameter); });
		}

		std::vector<PlacedCandidate> bindCandidates (const Analyzer &analyzer, const Token &name, const TokenSpan &span,
		                                             const std::vector<CallArgument> &arguments, const std::vector<Candidate> &group, const bool named,
		                                             const TypeArgumentList *written, bool allowCollection) {
			std::vector<PlacedCandidate>  v_placed;
			std::optional<BindingProblem> opt_firstProblem;
			bool                          b_optional = false;
			bool                          b_generic  = false;
			for (const Candidate &c_candidate : group) {
				const TypeParameterList *tpl_parameters = c_candidate.inferOwner ? c_candidate.inferOwner : typeParameters(*c_candidate.symbol);
				b_generic |= tpl_parameters != nullptr;
				if (written && !acceptsTypeArgumentCount(tpl_parameters, written->arguments.size())) continue;
				const auto &parameters = callable(*c_candidate.symbol)->parameters;
				if (!parameters.empty() && parameters.front().type.ellipsis() && analyzer.consoleOverload(*c_candidate.symbol)) {
					// Direct scalar overloads take priority, including for a single array. Reserve the last argument for a stream if declared.
					const bool withStream = parameters.size() == 2;
					if (allowCollection && !named && (!withStream || !arguments.empty())) {
						const std::size_t                   count = withStream ? arguments.size() - 1 : arguments.size();
						const ArgumentPlacement::Collection parts{ .first = 0, .count = count, .parameter = 0, .formatConsoleText = true };
						ArgumentPlacement placement{ .destinations = std::vector<std::size_t>(arguments.size()), .omitted = {}, .collection = parts };
						if (withStream) placement.destinations.back() = 1;
						v_placed.push_back({ .candidate = &c_candidate, .placement = std::move(placement), .parameters = nullptr });
					} else if (!opt_firstProblem) {
						opt_firstProblem = { .span = span, .message = "Expected positional console arguments", .declaration = &c_candidate.symbol->name };
					}
					continue;
				}
				PlacementResult pr_result = placeArguments(arguments, *c_candidate.symbol, span, false);
				if (auto *ap_placement = std::get_if<ArgumentPlacement>(&pr_result)) {
					v_placed.push_back({ .candidate = &c_candidate, .placement = std::move(*ap_placement), .parameters = tpl_parameters });
				} else {
					if (!opt_firstProblem) opt_firstProblem = std::get<BindingProblem>(std::move(pr_result));
					b_optional |= std::ranges::any_of(parameters, &ParameterDeclaration::isOptional);
				}
				if (allowCollection && c_candidate.symbol->kind != SymbolKind::Operator && !parameters.empty() && parameters.back().type.ellipsis()) {
					auto packed = placeArguments(arguments, *c_candidate.symbol, span, true);
					if (auto *placement = std::get_if<ArgumentPlacement>(&packed); placement && placement->collection)
						v_placed.push_back({ .candidate = &c_candidate, .placement = std::move(*placement), .parameters = tpl_parameters });
				}
			}
			if (v_placed.empty()) {
				if (!opt_firstProblem) rejectTypeArgumentCount(*written, *group.front().symbol, b_generic);
				if (const auto *parameter = opt_firstProblem->arrayParameter)
					throw cde::ClothDiagnostic(
					    Code::InvalidArgumentBinding, opt_firstProblem->message,
					    { { .span = opt_firstProblem->span, .text = opt_firstProblem->message },
						  { .span = *parameter->type.ellipsis(), .text = "Parameter '" + parameter->name.getLexeme() + "' takes one array argument here" } },
					    "Group the elements in square brackets or pass an existing array.");
				if (named || b_optional) fail(Code::InvalidArgumentBinding, opt_firstProblem->span, opt_firstProblem->message, opt_firstProblem->declaration);
				fail(Code::CallArity, span, "No overload of '" + name.getLexeme() + "' accepts these arguments", &group.front().symbol->name);
			}
			return v_placed;
		}

		bool inferCall (const Analyzer &analyzer, const PlacedCandidate &placed, const Symbol &context, const TokenSpan &span, const TypeArgumentList *written,
		                const std::vector<std::optional<ResolvedType>> &explicitTypes, const std::vector<ArgumentEvidence> &evidence,
		                const ResultTypes *expected, const bool report, Substitutions &arguments, ResultInference &resultInference,
		                std::optional<cde::ClothDiagnostic> &firstBoundFailure, std::optional<ResultInferenceDiagnostic> &firstResultFailure) {
			const std::vector<TypeParameterDeclaration> &v_parameters    = placed.parameters->parameters;
			const Symbol                                &sym_declaration = *placed.candidate->symbol;
			const ResultTypes                           &v_patterns      = analyzer.declarations.at(&sym_declaration).parameters;
			Inference                                    in_match{ .analyzer = analyzer, .arguments = arguments, .spans = {}, .report = report };
			InferenceSlots                               s_slots;
			const auto                                   rejectResult = [&] (ResultInferenceDiagnostic error) {
				if (report) throw error;
				if (!firstResultFailure) firstResultFailure = std::move(error);
				return false;
			};
			// With an explicit list, only its placeholders are inferred. Trailing parameters take their defaults.
			const std::size_t slotCount = written ? explicitTypes.size() : v_parameters.size();
			for (std::size_t st_slot = 0; st_slot < slotCount; ++st_slot) {
				const TypeParameterDeclaration *tp_parameter = &v_parameters[st_slot];
				if (written) {
					const std::optional<ResolvedType> &supplied = explicitTypes[st_slot];
					if (supplied) {
						arguments[tp_parameter] = *supplied;
						in_match.spans.emplace(tp_parameter, written->arguments[st_slot].getSpan());
						continue;
					}
				}
				if (!arguments.contains(tp_parameter)) s_slots.insert(tp_parameter);
			}
			const auto collectArguments = [&] (InferenceTier wanted, const InferenceSlots &slots) {
				if (slots.empty()) return true;
				for (std::size_t i = 0; i < evidence.size(); ++i) {
					const auto &[use, type, tier] = evidence[i];
					if (!type || tier != wanted) continue;
					std::set<std::pair<ResolvedType, ResolvedType>> seen;
					if (!in_match.collect(placed.placement.argumentType(v_patterns, i), *type, slots, use, seen, tier)) return false;
				}
				return true;
			};
			// Evidence within a tier must agree. Later tiers can only fill slots the earlier arguments left open.
			const auto resolved = [&] (const TypeParameterDeclaration *parameter) { return arguments.contains(parameter); };
			for (InferenceTier tier : { InferenceTier::Typed, InferenceTier::TypedArray }) {
				if (!collectArguments(tier, s_slots)) return false;
				std::erase_if(s_slots, resolved);
			}
			// A defaulted call gives a stronger fallback than a bare literal, but its own
			// arguments can be checked again once the enclosing result supplies a type.
			InferenceSlots nested;
			for (std::size_t i = 0; i < evidence.size() && !s_slots.empty(); ++i) {
				if (evidence[i].tier != InferenceTier::DefaultedCall) continue;
				const auto pattern = placed.placement.argumentType(v_patterns, i);
				for (const auto *parameter : s_slots)
					if (mentionsParameter(pattern, *parameter)) nested.insert(parameter);
			}
			for (const auto *parameter : nested) s_slots.erase(parameter);
			if (!collectArguments(InferenceTier::Literal, s_slots)) return false;
			const Substitutions defaults = in_match.deferLiteralWidths(s_slots);
			std::erase_if(s_slots, resolved);
			s_slots.insert(nested.begin(), nested.end());
			const ResultTypes &returns = analyzer.declarations.at(&sym_declaration).returns;
			if (!s_slots.empty() && expected && (expected->size() == returns.size() || returns.size() == 1)) {
				std::set<std::pair<ResolvedType, ResolvedType>> seen;
				for (std::size_t i = 0; i < expected->size(); ++i) {
					const ResolvedType &destination = (*expected)[i];
					if (destination.name.empty()) continue;
					const ResolvedType &pattern = returns[returns.size() == 1 ? 0 : i];
					// Only the outer result can gain nullability on assignment. Nested type arguments must match as written.
					const bool lift = destination.nullable() && !analyzer.mayBeAbsent(analyzer.boundShape(pattern));
					if (!in_match.collect(pattern, lift ? destination.element() : destination, s_slots, span, seen, InferenceTier::Result)) return false;
				}
			}
			// Only compare nested defaults with each other when no argument or destination settled the slot.
			std::erase_if(nested, [&] (const TypeParameterDeclaration *parameter) {
				const auto hint = arguments.find(parameter);
				if (hint == arguments.end()) return false;
				if (!analyzer.widthBound(*parameter) || analyzer.numeric(hint->second)) return true;
				// A conversion of the final value (for example to bool) cannot supply a numeric width.
				arguments.erase(hint);
				in_match.spans.erase(parameter);
				return false;
			});
			if (!collectArguments(InferenceTier::DefaultedCall, nested)) return false;
			for (const TypeParameterDeclaration &tp_parameter : v_parameters) {
				const bool inResult = s_slots.contains(&tp_parameter) &&
				                      std::ranges::any_of(returns, [&] (const ResolvedType &type) { return mentionsParameter(type, tp_parameter); });
				if (inResult && resultInference == ResultInference::Fixed) resultInference = ResultInference::Contextual;
				const auto fallback = defaults.find(&tp_parameter);
				if (const auto hint = arguments.find(&tp_parameter); hint != arguments.end()) {
					if (inResult && nested.contains(&tp_parameter)) resultInference = ResultInference::Defaulted;
					if (fallback == defaults.end()) continue;
					const ResolvedType &type = hint->second;
					if (type.primitiveFamily() == fallback->second.primitiveFamily() && type.unsignedInteger() == fallback->second.unsignedInteger()) continue;
				}
				if (fallback != defaults.end()) {
					if (inResult) resultInference = ResultInference::Defaulted;
					arguments.insert_or_assign(&tp_parameter, fallback->second);
					continue;
				}
				if (tp_parameter.defaultType) {
					if (inResult) resultInference = ResultInference::Defaulted;
					arguments.emplace(&tp_parameter, analyzer.substitute(analyzer.type(*tp_parameter.defaultType, sym_declaration), arguments));
					continue;
				}
				const auto        use     = written ? written->getSpan() : span;
				const std::string message = "Cannot infer type argument '" + tp_parameter.name.getLexeme() + "'";
				if (inResult)
					return rejectResult(
					    ResultInferenceDiagnostic(Code::GenericInferenceFailed, message,
						                          { { .span = use, .text = message }, { .span = tp_parameter.name.getSpan(), .text = "declared here" } }));
				if (report) fail(Code::GenericInferenceFailed, use, message, &tp_parameter.name);
				return false;
			}
			for (const TypeParameterDeclaration &tp_parameter : v_parameters) {
				const auto it_span = in_match.spans.find(&tp_parameter);
				try {
					analyzer.checkBounds(tp_parameter, arguments, context, it_span == in_match.spans.end() ? span : it_span->second);
				} catch (const cde::ClothDiagnostic &error) {
					if (error.getCode() != Code::UnsatisfiedGenericBound && error.getCode() != Code::ConflictingInterfaceApplication) throw;
					if (s_slots.contains(&tp_parameter) && it_span != in_match.spans.end()) return rejectResult(ResultInferenceDiagnostic(error));
					if (report) throw;
					if (!firstBoundFailure) firstBoundFailure = error;
					return false;
				}
			}
			return true;
		}

		CallMatch bestCallMatch (const Analyzer &analyzer, const std::string &spelling, const TokenSpan &span, std::vector<CallMatch> matches) {
			const CallRank mr_best = std::ranges::min_element(matches, {}, &CallMatch::rank)->rank;
			std::erase_if(matches, [mr_best] (const CallMatch &match) { return match.rank != mr_best; });
			if (std::ranges::all_of(matches, [&] (const CallMatch &m) { return m.parameters == matches.front().parameters; })) {
				const std::size_t st_omitted = std::ranges::min_element(matches, {}, &CallMatch::omittedCount)->omittedCount();
				std::erase_if(matches, [st_omitted] (const CallMatch &match) { return match.omittedCount() != st_omitted; });
			}
			if (matches.size() != 1) {
				if (std::ranges::any_of(matches, [] (const CallMatch &match) { return std::ranges::any_of(match.parameters, &ResolvedType::reference); })) {
					std::vector<cde::SourceLabel> labels{ { .span = span, .text = "ambiguous call" } };
					for (const CallMatch &match : matches) {
						const Symbol      &contract   = *match.candidate->symbol;
						std::string        signature  = spelling + "(";
						const ResultTypes &parameters = analyzer.declarations.at(&contract).parameters;
						for (std::size_t i = 0; i < parameters.size(); ++i) {
							if (signature.back() != '(') signature += ", ";
							if (parameters[i].reference() && !callable(contract)->parameters[i].isMutable()) signature += std::string(toString(KFinal)) + " ";
							signature += parameters[i].spelling();
						}
						labels.push_back({ .span = contract.name.getSpan(), .text = signature + ")" });
					}
					throw cde::ClothDiagnostic(Code::AmbiguousCall, "Ambiguous call to '" + spelling + "'", std::move(labels));
				}
				fail(Code::AmbiguousCall, span, "Ambiguous call to '" + spelling + "'", &matches.front().target().name);
			}
			return std::move(matches.front());
		}
	}

	bool usesBooleanArgumentConversion (const ResolvedType &parameter, const ResolvedType &argument) {
		if (parameter.convertsIntegerToBool(argument)) return true;
		// A contextual array literal can convert each element. The normal argument check still validates the full array shape.
		if (parameter.name != toString(KBoolean) || !hasArrayShape(parameter) || !hasArrayShape(argument)) return false;
		ResolvedType rt_leaf = argument;
		rt_leaf.suffixes.clear();
		return rt_leaf.integer();
	}

	bool validateArgumentLabels (const std::vector<CallArgument> &arguments) {
		std::map<std::string, const Token *> labels;
		for (const CallArgument &arg : arguments) {
			if (!arg.label && !labels.empty()) {
				fail(Code::InvalidArgumentBinding, arg.getSpan(), "Positional arguments must precede named arguments");
			}
			if (arg.label) {
				if (const auto [fst, snd] = labels.emplace(arg.label->getNameKey(), &*arg.label); !snd) {
					fail(Code::InvalidArgumentBinding, arg.label->getSpan(), "Duplicate argument label", fst->second);
				}
			}
		}
		return !labels.empty();
	}

	CallSelection BodyChecker::selectCall (const Token &name, const TokenSpan &span, const std::vector<CallArgument> &arguments,
	                                       const std::vector<Candidate> &group, const TypeArgumentList *typeArguments, const ResultTypes *knownArguments,
	                                       const ResultTypes *expected) const {
		const std::string &spelling = name.getLexeme();
		if (group.empty()) unknownName(name);
		std::vector<PlacedCandidate> v_placed =
		    bindCandidates(analyzer, name, span, arguments, group, validateArgumentLabels(arguments), typeArguments, !knownArguments);
		const bool hasGeneric = std::ranges::any_of(v_placed, &PlacedCandidate::parameters);
		const bool consoleOnly =
		    std::ranges::all_of(v_placed, [&] (const PlacedCandidate &placed) { return analyzer.consoleOverload(*placed.candidate->symbol); });
		std::vector<std::optional<ResolvedType>> explicitTypes;
		if (typeArguments) {
			for (const TypeReference &ref : typeArguments->arguments) {
				explicitTypes.push_back(ref.isPlaceholder() ? std::nullopt : std::optional{ bodyType(ref) });
				if (explicitTypes.back() && explicitTypes.back()->name == toString(KVoid))
					fail(Code::InvalidGenericArgument, ref.getSpan(), "A type argument must be a value type");
			}
		}
		std::vector<ArgumentProbe>    v_probes;
		std::vector<ArgumentEvidence> v_evidence;
		ExpressionFacts               ef_natural;
		BodyChecker                   natural            = makeProbe(&ef_natural);
		bool                          b_naturalContinues = true;
		std::optional<BodyChecker>    opt_unreachable;
		for (const CallArgument &arg : arguments) {
			BodyChecker                &bc_input = natural.onPath(b_naturalContinues, opt_unreachable);
			ArgumentProbe               ap_probe{ .result = {}, .before = bc_input.fs_flow, .after = bc_input.fs_flow };
			std::optional<ResolvedType> opt_evidence;
			if (knownArguments) {
				ap_probe.result = ExpressionInfo{ .types = { knownArguments->at(v_probes.size()) } };
			} else {
				BodyChecker bc_operand     = bc_input;
				bc_operand.heapDestination = arg.expression.get();
				try {
					ap_probe.result              = consoleOnly ? bc_operand.scalarInfo(*arg.expression) :
					                                             bc_operand.expression(*arg.expression, nullptr, false, {}, nullptr, /*allowPointer=*/true);
					const ResultKind rk_argument = ap_probe.result->resultKind();
					if (rk_argument == ResultKind::Empty)
						fail(Code::NoMatchingCall, span, "No overload of '" + spelling + "' accepts an argument that produces no value",
						     &group.front().symbol->name);
					if (rk_argument == ResultKind::Multiple)
						fail(Code::MultipleResultsInScalar, arg.expression->getSpan(), "A call argument requires one value");
					ap_probe.after = bc_input.fs_flow = std::move(bc_operand.fs_flow);
					b_naturalContinues &= ap_probe.result->fallsThrough;
				} catch (const cde::ClothDiagnostic &error) {
					// An inferred console argument has no destination to supply a width or an array element type.
					if (consoleOnly && (!typeArguments || error.getCode() == Code::VoidValue)) throw;
					if (!contextualFailure(error)) throw;
					if (hasGeneric) {
						BodyChecker bc_default     = bc_input;
						bc_default.heapDestination = arg.expression.get();
						try {
							if (error.getCode() == Code::IntegerRange || error.getCode() == Code::FloatRange) {
								bc_default.b_inferenceDefaults = true;
								opt_evidence                   = bc_default.scalar(*arg.expression);
							} else if (error.getCode() == Code::ExplicitNullableType) {
								// The inferred parameter supplies a destination for an array of possibly absent elements.
								if (const std::optional<ResolvedType> opt_array = bc_default.elementHint(*arg.expression, {}); opt_array && opt_array->array())
									opt_evidence = bc_default.scalar(*arg.expression, &*opt_array);
							}
						} catch (const cde::ClothDiagnostic &failure) {
							if (!contextualFailure(failure)) throw;
						}
					}
				}
			}
			if (ap_probe.result && ap_probe.result->resultKind() == ResultKind::Single && ap_probe.result->types.front().pointerDepth()) {
				const ResolvedType &actual = ap_probe.result->types.front();
				// An explicit pointer or reference to its slot promises a call-scoped borrow. A generic value parameter can retain its argument.
				std::erase_if(v_placed, [&] (const PlacedCandidate &placed) {
					const auto &signature = analyzer.declarations.at(placed.candidate->symbol);
					// Ownership intrinsics check the named owner before inferring their parameter.
					if (consumesHeapOwner(signature.intrinsic)) return false;
					const auto &parameter = signature.parameters[placed.placement.destinations[v_probes.size()]];
					if (parameter.reference())
						return parameter.element() != actual && (!ap_probe.result->storage || parameter.element() != ap_probe.result->storage->type);
					return !parameter.pointerDepth() || !analyzer.accepts(parameter, actual);
				});
				if (v_placed.empty())
					fail(Code::NoMatchingCall, arg.getSpan(), "A pointer argument requires a parameter accepting " + actual.spelling(),
					     &group.front().symbol->name);
			}
			if (hasGeneric) {
				const ElementEvidence ee_kind = knownArguments ? ElementEvidence::Typed : elementEvidence(*arg.expression, &ef_natural);
				if (ee_kind != ElementEvidence::None && ap_probe.result && ap_probe.result->fallsThrough) opt_evidence = ap_probe.result->types.front();
				InferenceTier it_tier = InferenceTier::Typed;
				if (opt_evidence && (ee_kind == ElementEvidence::Defaulted || (ap_probe.result && ap_probe.result->resultUsesTypeDefault)))
					it_tier = InferenceTier::DefaultedCall;
				else if (ee_kind == ElementEvidence::Literal)
					it_tier = InferenceTier::Literal;
				else if (!knownArguments && dynamic_cast<const ArrayLiteral *>(arg.expression.get()))
					it_tier = InferenceTier::TypedArray;
				v_evidence.push_back({ .use = arg.getSpan(), .type = std::move(opt_evidence), .tier = it_tier });
			}
			v_probes.push_back(std::move(ap_probe));
		}
		// Each call form keeps the existing concrete, generic and conversion priorities.
		const auto it_firstPacked  = std::stable_partition(v_placed.begin(), v_placed.end(), [] (const PlacedCandidate &p) { return !p.placement.collection; });
		const auto concrete        = [] (const PlacedCandidate &p) { return !p.parameters; };
		const auto it_firstGeneric = std::stable_partition(v_placed.begin(), it_firstPacked, concrete);
		// Try ordinary typed collections before converting arbitrary printable values to text.
		const auto it_consoleParts =
		    std::stable_partition(it_firstPacked, v_placed.end(), [] (const PlacedCandidate &p) { return !p.placement.collection->formatConsoleText; });
		const auto                  it_packedGeneric = std::stable_partition(it_firstPacked, it_consoleParts, concrete);
		std::vector<CallMatch>      matches, v_booleanConversions;
		std::optional<std::size_t>  rejectedReference;
		bool                        rejectedHeapOwner      = false;
		const Expression           *rejectedTransfer       = nullptr;
		const ParameterDeclaration *referenceParameter     = nullptr;
		std::size_t                 st_ordinaryConversions = 0;
		const Symbol               *inaccessible = nullptr, *sym_privateConversion = nullptr;
		const auto                  fn_addMatch = [&] (CallMatch &match, const Symbol *hidden) {
			if (hidden)
				(match.convertsIntegerToBool ? sym_privateConversion : inaccessible) = hidden;
			else
				(match.convertsIntegerToBool ? v_booleanConversions : matches).push_back(std::move(match));
		};
		std::optional<cde::ClothDiagnostic>               opt_boundFailure;
		std::optional<cde::ClothDiagnostic>               variadicFailure;
		std::optional<ResultInferenceDiagnostic>          resultFailure;
		bool                                              b_inferred = false, retryWithResult = false;
		std::vector<std::pair<CallMatch, const Symbol *>> v_contextual;
		const auto                                        tryContextual = [&] {
			// An exact or assignable ordinary match ends this overload group's search.
			if (matches.empty()) {
				for (std::pair<CallMatch, const Symbol *> &entry : v_contextual) {
					CallMatch      &match = entry.first;
					ExpressionFacts ef_trial;
					BodyChecker     trial = makeProbe(&ef_trial);
					try {
						if (match.groupedArguments) {
							trial.checkArguments(*match.groupedArguments, match, groupTail(v_probes, *match.placement.collection, ArgumentProbe{}), true);
						} else {
							const bool continues = trial.checkArguments(arguments, match, v_probes, true);
							if (!record && !we_capture) match.trial = { std::move(trial.fs_flow), continues };
						}
					} catch (const cde::ClothDiagnostic &error) {
						if (const bool b_private = error.getCode() == Code::PrivateClassMember || error.getCode() == Code::PrivateNestedType;
						    b_private && group.size() > 1 && !dynamic_cast<const IntrinsicDiagnostic *>(&error))
							continue;
						if (contextualFailure(error)) {
							// A literal outside the provisional width can fit when a caller supplies a wider result.
							retryWithResult |= match.resultInference != ResultInference::Fixed;
							if (group.size() == 1) rememberVariadicFailure(variadicFailure, match, arguments, error);
							continue;
						}
						throw;
					}
					fn_addMatch(match, entry.second);
				}
			}
			v_contextual.clear();
		};
		for (auto it_placed = v_placed.begin(); it_placed != v_placed.end(); ++it_placed) {
			if ((it_placed == it_firstPacked || it_placed == it_consoleParts) && it_placed != v_placed.begin()) {
				tryContextual();
				if (!matches.empty() || !v_booleanConversions.empty() || inaccessible || sym_privateConversion) break;
			}
			if (it_placed->parameters && (it_placed == it_firstGeneric || it_placed == it_packedGeneric)) {
				tryContextual();
				if (!matches.empty()) break;
				st_ordinaryConversions = v_booleanConversions.size();
			}
			PlacedCandidate       &pc_placed         = *it_placed;
			const Candidate       &candidate         = *pc_placed.candidate;
			ArgumentPlacement     &ap_placement      = pc_placed.placement;
			const Symbol          &symbol            = *candidate.symbol;
			const DeclarationInfo &info              = analyzer.declarations.at(&symbol);
			Substitutions          substitutions     = candidate.arguments;
			ResultInference        resultInference   = ResultInference::Fixed;
			const Binding         *heapOwner         = nullptr;
			if (pc_placed.parameters) {
				if (consumesHeapOwner(info.intrinsic)) {
					const auto *operand = dynamic_cast<const NameExpression *>(arguments.front().expression.get());
					heapOwner           = operand ? local(operand->name.getNameKey()) : nullptr;
					if (!heapOwner || (!heapOwner->heapAllocation && !heapOwner->pendingHeapResult)) {
						rejectedHeapOwner = true;
						continue;
					}
					// A narrowed read still consumes the whole declared slot.
					substitutions.emplace(&pc_placed.parameters->parameters.front(), *heapOwner->type);
				}
				const bool singleTemplate = it_firstPacked == v_placed.end() ? v_placed.end() - it_firstGeneric == 1 :
				                                                               ap_placement.collection && v_placed.end() - it_packedGeneric == 1;
				if (!inferCall(analyzer, pc_placed, context, span, typeArguments, explicitTypes, v_evidence, expected, singleTemplate, substitutions,
				               resultInference, opt_boundFailure, resultFailure))
					continue;
				b_inferred = true;
			}
			CallMatch  match{ .candidate       = &candidate,
			                  .placement       = std::move(ap_placement),
			                  .parameters      = {},
			                  .substitutions   = {},
			                  .consumedOwner   = heapOwner ? heapOwner->name : nullptr,
			                  .resultInference = resultInference };
			const bool consoleParts = match.placement.collection && match.placement.collection->formatConsoleText;
			// Prefer a matching stream overload to formatting the stream enum as the last value.
			if (consoleParts && info.parameters.size() == 1) match.rank = CallRank::Assignable;
			bool eligible = true;
			for (std::size_t i = 0; i < arguments.size(); ++i) {
				ResolvedType parameter = analyzer.substitute(match.placement.argumentType(info.parameters, i), substitutions);
				if (candidate.numericLiteralContext && analyzer.program.isNumber(parameter) &&
				    elementEvidence(*arguments[i].expression) == ElementEvidence::Literal)
					parameter = *candidate.numericLiteralContext;
				match.parameters.push_back(parameter);
				const std::optional<ExpressionInfo> &opt_result = v_probes[i].result;
				const Expression                    &argument   = *arguments[i].expression;
				const bool                           offersCell = opt_result ? opt_result->suppliesHeapCell(argument) :
				                                                               dynamic_cast<const HeapAllocationExpression *>(&argument) != nullptr;
				const bool element = match.placement.collection && match.placement.destinations[i] == match.placement.collection->parameter;
				// Collection copies element values. Explicit storage transfers require a whole parameter.
				const bool acceptsCell = element ? !(dynamic_cast<const HeapAllocationExpression *>(&argument) || (opt_result && opt_result->consumedOwner)) :
				                                   info.acceptsHeapArguments && !parameter.borrowDepth() &&
				                                       (!opt_result || !opt_result->consumedOwner || opt_result->types.front() == parameter);
				if (offersCell && !acceptsCell) {
					rejectedTransfer = &argument;
					eligible         = false;
					break;
				}
				if (consoleParts && element) continue;
				if (parameter.reference()) {
					const ParameterDeclaration &declaration = match.parameterForArgument(i);
					if (opt_result && opt_result->referenceStorage(parameter.element(), declaration.isMutable())) continue;
					rejectedReference  = i;
					referenceParameter = &declaration;
					eligible           = false;
					break;
				}
				if (opt_result && opt_result->fallsThrough) {
					const ResolvedType &rt_actual = opt_result->types.front();
					if (rt_actual == parameter) continue;
					// Check a process status at its source width before converting it to the library's isize parameter.
					if (exitsProcess(info.intrinsic) && match.placement.destinations[i] == 0 && rt_actual.integer()) {
						match.parameters.back() = rt_actual;
						match.rank              = std::max(match.rank, CallRank::Assignable);
						continue;
					}
					if (opt_result->resultUsesTypeDefault) {
						match.rank = CallRank::Contextual;
						continue;
					}
					match.convertsIntegerToBool |= usesBooleanArgumentConversion(parameter, rt_actual);
				}
				if (opt_result && (!opt_result->fallsThrough || analyzer.accepts(parameter, opt_result->types.front()))) {
					match.rank = std::max(match.rank, CallRank::Assignable);
					continue;
				}
				match.rank = CallRank::Contextual;
			}
			if (!eligible) continue;
			const Symbol *sym_private = nullptr;
			if (!analyzer.accessible(candidate, context))
				sym_private = &symbol;
			else if (!candidate.dispatch && candidate.overridingMethod && !analyzer.accessible(*candidate.overridingMethod->symbol, context))
				sym_private = candidate.overridingMethod->symbol;
			match.substitutions = std::move(substitutions);
			if (match.placement.collection)
				groupCall(match, arguments, analyzer.substitute(info.parameters[match.placement.collection->parameter], match.substitutions), span);
			if (match.rank == CallRank::Contextual || match.groupedArguments)
				v_contextual.emplace_back(std::move(match), sym_private);
			else
				fn_addMatch(match, sym_private);
		}
		tryContextual();
		if (matches.empty()) {
			// Conversion is a fallback after ordinary and generic matches, including their visibility checks.
			const TokenSpan accessSpan = spelling == toString(KNew) ? name.getSpan() : span;
			if (inaccessible) analyzer.requireAccess(*inaccessible, context, accessSpan);
			if (st_ordinaryConversions) v_booleanConversions.erase(v_booleanConversions.begin() + st_ordinaryConversions, v_booleanConversions.end());
			matches = std::move(v_booleanConversions);
			if (matches.empty() && sym_privateConversion) analyzer.requireAccess(*sym_privateConversion, context, accessSpan);
		}
		if (matches.empty()) {
			if (rejectedHeapOwner)
				fail(Code::InvalidHeapOwnership, arguments.front().expression->getSpan(), spelling + " requires a local that owns a heap allocation");
			if (rejectedTransfer)
				fail(Code::InvalidHeapOwnership, rejectedTransfer->getSpan(), "A heap cell requires a direct Cloth value parameter with the same payload type");
			if (rejectedReference) {
				const char *requirement = referenceParameter->isMutable() ? "A writable reference requires writable storage matching " :
				                                                            "A read-only reference requires addressable storage matching ";
				fail(Code::InvalidStorageReference, arguments[*rejectedReference].getSpan(), requirement + referenceParameter->type.getSpelling(),
				     &referenceParameter->name);
			}
			if (!b_inferred && opt_boundFailure) throw *opt_boundFailure;
			if (resultFailure && (!b_inferred || !expected)) throw *resultFailure;
			if (variadicFailure) throw *variadicFailure;
			const std::string          message = "No overload of '" + spelling + "' accepts these arguments";
			const cde::ClothDiagnostic error(Code::NoMatchingCall, message,
			                                 { { .span = span, .text = message }, { .span = group.front().symbol->name.getSpan(), .text = "declared here" } });
			if (retryWithResult) throw ResultInferenceDiagnostic(error);
			throw error;
		}
		CallMatch best = bestCallMatch(analyzer, spelling, span, std::move(matches));
		if (best.placement.collection) v_probes = groupTail(v_probes, *best.placement.collection, ArgumentProbe{});
		return { .match = std::move(best), .probes = std::move(v_probes), .naturalFlow = std::move(natural.fs_flow), .naturalContinues = b_naturalContinues };
	}
}
