// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/types/Generics.rst

#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/type_views.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	namespace {
		// An intersection may reach the same interface through several ancestors or different written bounds.
		template <typename Resolve>
		void checkBoundInterfaces (const Analyzer &analyzer, const TypeParameterDeclaration &parameter, const Resolve &resolve, const TokenSpan *use) {
			if (parameter.bounds.size() < 2) return;
			using Applications = std::map<ResolvedType, TokenSpan>;
			std::map<const Symbol *, Applications> m_interfaces;
			for (const TypeParameterBound &tp_bound : parameter.bounds) {
				const TypeReference *tr_bound = std::get_if<TypeReference>(&tp_bound.value);
				if (!tr_bound) continue;
				ResolvedType rt_required = resolve(*tr_bound);
				if (rt_required.nullable()) rt_required = rt_required.element();
				if (!rt_required.declaration || !rt_required.suffixes.empty()) continue;
				hasTypeView(analyzer, rt_required, [&] (const ResolvedType &view) {
					if (!asInterface(view.declaration)) return false;
					Applications &m_prior = m_interfaces[view.declaration];
					if (m_prior.contains(view)) return false;
					for (const Applications::value_type &entry : m_prior) {
						if (possibleView(view, entry.first)) continue;
						std::vector<cde::SourceLabel> v_labels;
						if (use) v_labels.push_back({ .span = *use, .text = "type argument here" });
						v_labels.push_back({ .span = tr_bound->getSpan(), .text = "requires " + view.spelling() });
						v_labels.push_back({ .span = entry.second, .text = "requires " + entry.first.spelling() });
						throw cde::ClothDiagnostic(Code::ConflictingInterfaceApplication,
						                           "Conflicting interface applications for '" + parameter.name.getLexeme() + "'", std::move(v_labels));
					}
					m_prior.emplace(view, tr_bound->getSpan());
					return false;
				});
			}
		}
	}

	void Analyzer::checkArrayBound (const TypeParameterDeclaration &parameter, const ResolvedType &shape, const TokenSpan &where) const {
		std::set<const TypeParameterDeclaration *>      s_active{ &parameter };
		std::set<ResolvedType>                          s_complete;
		const std::function<void(const ResolvedType &)> visit = [&] (const ResolvedType &part) {
			if (s_complete.contains(part)) return;
			if (part.parameter) {
				if (!s_active.insert(part.parameter).second) fail(Code::InvalidGenericBound, where, "Cyclic array bound", &part.parameter->name);
				if (s_active.size() > MAX_TYPE_ARG_NESTING)
					fail(Code::GenericSubstitutionNesting, where, "Array bound nesting limit exceeded", &parameter.name);
				for (const ResolvedType &rt_next : typeBounds(part))
					if ((rt_next.nullable() ? rt_next.element() : rt_next).array()) visit(rt_next);
				s_active.erase(part.parameter);
			}
			for (const ResolvedType &rt_argument : part.arguments()) visit(rt_argument);
			s_complete.insert(part);
		};
		visit(shape);
	}

	const NumericWidthBound *Analyzer::widthBound (const TypeParameterDeclaration &parameter) const {
		return parameterContract(parameter).parameter->widthBound();
	}

	void Analyzer::checkDeclaredBounds (const TypeParameterDeclaration &parameter, const Symbol &symbol) const {
		using NominalBounds     = std::map<ResolvedType, const Token *>;
		using ConstructorBounds = std::map<ResultTypes, const Token *>;
		NominalBounds     m_nominal;
		ConstructorBounds m_constructors;
		const Token      *t_classBound = nullptr, *t_nullable = nullptr, *t_present = nullptr, *t_equality = nullptr;
		const auto        typeBoundCount =
		    std::ranges::count_if(parameter.bounds, [] (const TypeParameterBound &bound) { return !std::holds_alternative<EqualityBound>(bound.value); });
		for (const TypeParameterBound &tp_bound : parameter.bounds) {
			if (const auto *equality = std::get_if<EqualityBound>(&tp_bound.value)) {
				if (t_equality) fail(Code::InvalidGenericBound, tp_bound.getSpan(), "Duplicate equality bound", t_equality);
				t_equality = &equality->operation;
			} else if (const auto *width = std::get_if<NumericWidthBound>(&tp_bound.value)) {
				if (typeBoundCount != 1)
					fail(Code::InvalidGenericBound, tp_bound.getSpan(), std::format("{} must be the only type bound", width->spelling()), &parameter.name);
			} else if (const ConstructorBound *cb_bound = std::get_if<ConstructorBound>(&tp_bound.value)) {
				ResultTypes v_signature;
				for (const ParameterDeclaration &pd_argument : cb_bound->declaration.parameters) {
					if (pd_argument.type.isReference() || pd_argument.type.getPointerDepth())
						fail(Code::InvalidStorageReference, pd_argument.type.getSpan(), "A constructor bound requires value parameters");
					v_signature.push_back(type(pd_argument.type, symbol));
				}
				const Token                                       &t_keyword   = cb_bound->declaration.keyword;
				const std::pair<ConstructorBounds::iterator, bool> it_previous = m_constructors.emplace(std::move(v_signature), &t_keyword);
				if (!it_previous.second) fail(Code::InvalidGenericBound, tp_bound.getSpan(), "Duplicate constructor bound", it_previous.first->second);
				t_present = &t_keyword;
			} else {
				const auto        &tr_bound    = std::get<TypeReference>(tp_bound.value);
				const ResolvedType rt_required = type(tr_bound, symbol);
				const ResolvedType rt_payload  = rt_required.nullable() ? rt_required.element() : rt_required;
				if (rt_payload.array() || program.isNumber(rt_payload)) {
					if (typeBoundCount > 1)
						fail(Code::InvalidGenericBound, tr_bound.getSpan(), rt_required.spelling() + " must be the only type bound", &parameter.name);
					if (rt_payload.array()) checkArrayBound(parameter, rt_required, tr_bound.getSpan());
				} else if (!asClass(rt_payload.declaration) && !asInterface(rt_payload.declaration)) {
					fail(Code::InvalidGenericBound, tr_bound.getSpan(), "Expected a class, interface, or array bound", &parameter.name);
				}
				const std::pair<NominalBounds::iterator, bool> it_previous = m_nominal.emplace(rt_payload, &tr_bound.getName());
				if (!it_previous.second)
					fail(Code::InvalidGenericBound, tr_bound.getSpan(), "Duplicate bound '" + rt_required.spelling() + "'", it_previous.first->second);
				if (!rt_payload.array() && asClass(rt_payload.declaration)) {
					if (t_classBound) fail(Code::InvalidGenericBound, tr_bound.getSpan(), "A parameter can have only one class bound", t_classBound);
					t_classBound = &tr_bound.getName();
				}
				(rt_required.nullable() ? t_nullable : t_present) = &tr_bound.getName();
			}
			if (t_nullable && t_present)
				fail(Code::InvalidGenericBound, t_nullable->getSpan(), "Nullable and non-nullable bounds cannot be combined", t_present);
		}
		checkBoundInterfaces(*this, parameter, [&] (const TypeReference &ref) { return type(ref, symbol); }, nullptr);
	}

	bool Analyzer::acceptsBound (const ResolvedType &required, const ResolvedType &actual) const {
		if (required.nullable() != actual.nullable()) return false;
		if (!(required.nullable() ? required.element() : required).array()) return accepts(required, actual);
		if (!program.numberInterface || required.declaration != program.numberInterface) return required == actual;
		if (required.suffixes != actual.suffixes) return false;
		ResolvedType rt_leaf = actual;
		rt_leaf.suffixes.clear();
		return accepts(ownerType(*program.numberInterface), rt_leaf);
	}

	void Analyzer::checkBounds (const ResolvedType &type, const TokenSpan &where, const Symbol &use) const {
		type.visitApplications([&] (const ResolvedType &rtType) {
			if (rtType.declaration && rtType.declaration == program.rangeStruct && !numeric(rtType.arguments().front()))
				fail(Code::InvalidRangeValue, where, "Range endpoints must be numeric");
			const Substitutions m_arguments = argumentsOf(rtType);
			for (const auto &key : m_arguments | std::views::keys) {
				checkBounds(*key, m_arguments, use, where);
			}
		});
	}

	void Analyzer::checkBounds (const TypeParameterDeclaration &parameter, const Substitutions &arguments, const Symbol &use, const TokenSpan &where) const {
		const ParameterContract pc_contract = parameterContract(parameter);
		if (pc_contract.parameter->bounds.empty()) return;
		const ResolvedType                                       rt_actual  = boundShape(arguments.at(&parameter));
		const Symbol                                            &sym_origin = *m_genericOwners.at(pc_contract.parameter);
		const std::function<ResolvedType(const TypeReference &)> resolve    = [&] (const TypeReference &reference) {
			return substitute(substitute(type(reference, sym_origin), pc_contract.arguments), arguments);
		};
		checkBoundInterfaces(*this, *pc_contract.parameter, resolve, &where);
		for (const TypeParameterBound &tp_bound : pc_contract.parameter->bounds) {
			if (const TypeReference *tr_bound = std::get_if<TypeReference>(&tp_bound.value)) {
				if (acceptsBound(boundShape(resolve(*tr_bound)), rt_actual)) continue;
			} else if (const auto *constructor = std::get_if<ConstructorBound>(&tp_bound.value)) {
				ResultTypes v_required;
				for (const ParameterDeclaration &pd_param : constructor->declaration.parameters) v_required.push_back(resolve(pd_param.type));
				if (constructorFor(rt_actual, v_required, rt_actual.parameter ? nullptr : &use) || hasConstructorProof(rt_actual, v_required)) continue;
			} else if (const auto *equality = std::get_if<EqualityBound>(&tp_bound.value)) {
				if (satisfiesEqualityBound(rt_actual, equality->operation, sym_origin)) continue;
			} else if (const auto *width = std::get_if<NumericWidthBound>(&tp_bound.value)) {
				using Kind = NumericWidthBound::Kind;
				if (width->kind == Kind::Float) {
					if (rt_actual.floating()) continue;
				} else if (rt_actual.integer() && (!rt_actual.parameter || rt_actual.widthBound())) {
					// The primitive integer implementation covers both signs and cannot promise either bound.
					if (rt_actual.unsignedInteger() == (width->kind == Kind::UnsignedInteger)) continue;
				}
			}
			const char *requirement = std::holds_alternative<EqualityBound>(tp_bound.value) ? "requires built-in equality or an unambiguous public ==" :
			                                                                                  "unsatisfied bound";
			throw cde::ClothDiagnostic(Code::UnsatisfiedGenericBound,
			                           rt_actual.spelling() + " does not satisfy the bounds of '" + parameter.name.getLexeme() + "'",
			                           { { .span = where, .text = "type argument here" }, { .span = tp_bound.getSpan(), .text = requirement } });
		}
	}
}
