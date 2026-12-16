// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <cde/cloth_diagnostic.hpp>
#include <semantic/checked_program.hpp>

namespace cloth {
	struct ArrayLiteral;
	struct CallArgument;
	struct IntrinsicTypeDeclaration;
	struct OperatorMember;
	struct StateSelectionDeclaration;
}

namespace cloth::semantic {

	// Built-in providers are selected by identifier after the provider-access operator.
	namespace provider {
		inline constexpr std::string_view S_SIZE   = "size";
		inline constexpr std::string_view S_TYPE   = "type";
		inline constexpr std::string_view S_STRING = "str";
		inline constexpr std::string_view S_MIN    = "min";
		inline constexpr std::string_view S_MAX    = "max";
		inline constexpr std::string_view S_NAME = "name", S_VALUES = "values";
		inline constexpr std::string_view S_ELEMENT = "element", S_RANK = "rank", S_EXTENT = "extent", S_WIDTH = "width";
		inline constexpr std::string_view S_ISARRAY = "isarray", S_HASEXTENT = "hasextent", S_ISUNSIGNED = "isunsigned", S_ISNUMERIC = "isnumeric";
	}

	// Ordinary expressions diagnose invalid literals. Constant initializers defer arithmetic errors until a value is required.
	enum class NumericCheck { Ordinary, Deferred, Required };

	ResolvedType    numericOperationType (const ResolvedType &left, const ResolvedType &right);
	double          floatingLiteral (std::string_view text, unsigned width);
	NumericConstant numericLimit (const ResolvedType &type, TargetLayout layout, bool maximum);
	NumericConstant numericStep (const NumericConstant &value, const ResolvedType &type, Operator op, TargetLayout layout);
	int             compareIntegers (const IntegerConstant &left, const IntegerConstant &right);
	void            checkNumeric (const Expression &node, ExpressionInfo &result, const ExpressionFacts &facts, TargetLayout layout, NumericCheck mode);
	void            requireFinite (const Expression &operand, const ExpressionFacts &facts, cde::DiagnosticCode code);
	void            requirePresentOperand (const ResolvedType &type, const TokenSpan &use);
	std::optional<ArrayMutation> arrayMutationNamed (std::string_view name);
	IntegerConstant              constantStringSize (std::string_view text);
	std::optional<std::string>   constantEnumName (const ExpressionInfo &value);
	bool                         isPrimitiveLiteral (const Expression &node);
	bool                         textMethodNamed (std::string_view name, const ResolvedType &receiver);
	bool                         checksNumericMethod (std::string_view name);
	bool                         usesBooleanArgumentConversion (const ResolvedType &parameter, const ResolvedType &argument);
	ResolvedType                 comparisonShape (ResolvedType type, const ArrayLiteral *literal = nullptr);
	ResolvedType                 refineShape (ResolvedType target, const ResolvedType &source, const TokenSpan *use = nullptr);
	ResolvedType                 commonShape (ResolvedType left, const ResolvedType &right);

	using Code       = cde::DiagnosticCode;
	using Candidates = std::vector<const Symbol *>;

	// The enclosing overload cannot change an intrinsic expression or explicit type.
	struct IntrinsicDiagnostic : cde::ClothDiagnostic {
		using ClothDiagnostic::ClothDiagnostic;

		explicit IntrinsicDiagnostic (const ClothDiagnostic &error) : ClothDiagnostic(error) {
		}
	};

	// A different expected result from an enclosing overload can change this diagnostic.
	struct ResultInferenceDiagnostic : cde::ClothDiagnostic {
		using ClothDiagnostic::ClothDiagnostic;

		explicit ResultInferenceDiagnostic (const ClothDiagnostic &error) : ClothDiagnostic(error) {
		}
	};

	bool contextualFailure (const cde::ClothDiagnostic &error);
	bool validateArgumentLabels (const std::vector<CallArgument> &arguments);

	[[noreturn]] void                fail (Code code, const TokenSpan &span, std::string message, const Token *related = nullptr);
	[[noreturn]] void                incomparableTypes (const Token &operation, const ResolvedType &left, const ResolvedType &right);
	[[noreturn]] void                unknownName (const Token &name);
	[[noreturn]] void                duplicateBinding (const Token &name, const Token &previous);
	const StateSelectionDeclaration *stateSelection (const Symbol &symbol);
	bool                             acceptsTypeArgumentCount (const TypeParameterList *parameters, std::size_t count);
	[[noreturn]] void                rejectTypeArgumentCount (const TypeArgumentList &arguments, const Symbol &declaration, bool generic);
	const CallableSignature         *callable (const Symbol &symbol);
	const TypeParameterList         *typeParameters (const Symbol &symbol);
	const IntrinsicTypeDeclaration  *asIntrinsicType (const Symbol *symbol);
	const Symbol                    &objectRoot ();
	const TypeReference             &fieldType (const Symbol &symbol);
	const OperatorMember            &operatorForm (const Symbol &symbol);
	const TypeReference             *widthSelector (const Symbol &symbol);

	struct Candidate {
		const Symbol               *symbol;
		Substitutions               arguments        = {};
		const TypeParameterList    *inferOwner       = nullptr;
		std::optional<MethodRef>    overridingMethod = std::nullopt;
		std::optional<CallDispatch> dispatch         = std::nullopt;
		unsigned                    operatorWidth    = 0;
		// A comparison through a type parameter uses the supplied type's public operator.
		bool viaGenericEquality = false;
		// A scalar state receiver supplies the width for numeric literal arguments to Number parameters.
		std::optional<ResolvedType> numericLiteralContext = {};
	};
}
