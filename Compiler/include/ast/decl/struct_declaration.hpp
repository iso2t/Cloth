// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/function_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <token/token.hpp>

namespace cloth {

	struct StructFieldDeclaration {
		TypeReference        type;
		Token                name;
		std::optional<Token> visibility  = std::nullopt;
		PublicBlockOrigin    publicBlock = nullptr;

		[[nodiscard]] TokenSpan getSpan () const {
			return TokenSpan::spanThrough(visibility ? visibility->getSpan() : type.getSpan(), name.getSpan());
		}
	};

	struct OperatorMember {
		std::optional<TypeReference> selector;
		bool                         rightReceiver;
		bool                         provider;
	};

	struct MethodDeclaration : CallableDeclaration, StateMember {
		std::optional<OperatorMember>    operatorMember;
		std::optional<TokenSpan>         overridePrefix;
		std::optional<TokenSpan>         virtualPrefix;
		std::optional<TypeParameterList> typeParameters;

		MethodDeclaration (const Token &keyword, const Token &name, std::vector<TypeReference> returnTypes, std::vector<ParameterDeclaration> parameters,
		                   FunctionBody body, std::optional<Token> visibility = std::nullopt, std::optional<OperatorMember> operatorMember = std::nullopt,
		                   const std::optional<TokenSpan> &overridePrefix = std::nullopt, const std::optional<TokenSpan> &virtualPrefix = std::nullopt,
		                   std::optional<TypeParameterList> typeParameters = std::nullopt) :
		    CallableDeclaration(keyword, name, std::move(parameters), std::move(body),
			                    visibility ? visibility->getSpan() : virtualPrefix.value_or(overridePrefix.value_or(keyword.getSpan())), std::move(returnTypes),
			                    visibility),
		    operatorMember(std::move(operatorMember)),
		    overridePrefix(overridePrefix),
		    virtualPrefix(virtualPrefix),
		    typeParameters(std::move(typeParameters)) {
		}

		[[nodiscard]] TokenSpan getSpan () const override {
			return span;
		}
	};

	struct StructDeclaration : TypeDeclaration {
		Token                               keyword;
		std::vector<StructFieldDeclaration> fields;
		std::vector<MethodDeclaration>      methods;
		std::vector<FunctionDeclaration>    functions;
		std::vector<ConstantDeclaration>    constants;
		std::optional<TypeParameterList>    typeParameters;

		StructDeclaration (const Token &keyword, const Token &name, std::vector<StructFieldDeclaration> fields, std::optional<Token> visibility, TokenSpan span,
		                   std::vector<MethodDeclaration> methods = {}, std::optional<TypeParameterList> typeParameters = std::nullopt,
		                   std::vector<TypeDeclarationPtr> nestedTypes = {}, std::vector<FunctionDeclaration> functions = {},
		                   std::vector<ConstantDeclaration> constants = {}) :
		    TypeDeclaration(name, std::move(visibility), std::move(span), std::move(nestedTypes)),
		    keyword(keyword),
		    fields(std::move(fields)),
		    methods(std::move(methods)),
		    functions(std::move(functions)),
		    constants(std::move(constants)),
		    typeParameters(std::move(typeParameters)) {
		}
	};

	struct IntrinsicTypeDeclaration : TypeDeclaration {
		IntrinsicBinding               binding;
		std::optional<TypeReference>   parent;
		std::vector<MethodDeclaration> methods;
		TypeParameterDeclaration       self;

		IntrinsicTypeDeclaration (const Token &name, std::optional<Token> visibility, TokenSpan span, IntrinsicBinding binding,
		                          std::optional<TypeReference> parent, std::vector<MethodDeclaration> methods) :
		    TypeDeclaration(name, std::move(visibility), std::move(span)),
		    binding(std::move(binding)),
		    parent(std::move(parent)),
		    methods(std::move(methods)),
		    self{ .name          = Token(std::string(toString(KSelf)), TokenType::Keyword, name.getSpan()),
			      .primitiveSelf = primitiveFamilyForBinding(this->binding.getId()) } {
		}
	};
}
