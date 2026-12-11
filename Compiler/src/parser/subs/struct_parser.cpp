// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/types/Declarations.rst

#include <format>
#include <optional>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <parser/parser.hpp>
#include <parser/subs/delimited_parser.hpp>
#include <parser/subs/function_parser.hpp>
#include <parser/subs/struct_parser.hpp>
#include <parser/subs/type_parser.hpp>
#include <token/token.hpp>

namespace cloth {

	StructDeclaration StructParser::parse (const Token &keyword, std::optional<Token> visibility) const {
		const Token                         t_name             = p_parser.expect(TokenType::Identifier, "a struct name");
		std::optional<TypeParameterList>    opt_typeParameters = p_parser.p_typeParser.parseTypeParameters();
		std::vector<TypeDeclarationPtr>     v_nestedTypes;
		std::vector<StructFieldDeclaration> v_fields;
		std::vector<MethodDeclaration>      v_methods;
		std::vector<FunctionDeclaration>    functions;
		std::vector<ConstantDeclaration>    constants;
		if (!p_parser.consumeEmptyTypeHeader("struct header")) {
			const auto parseItem = [&] (const PublicBlockOrigin &publicBlock) {
				if (p_parser.startsTypeDeclaration()) {
					v_nestedTypes.emplace_back(p_parser.parseNestedTypeDeclaration(publicBlock));
					return;
				}
				std::optional<Token> memberVisibility = p_parser.parseVisibility();
				if (p_parser.atKeyword(KConst)) {
					constants.emplace_back(p_parser.parseConstant(std::move(memberVisibility))).publicBlock = publicBlock;
					return;
				}
				if (p_parser.atKeyword(KFn)) {
					functions.emplace_back(p_parser.p_functionParser.parseFunction(std::move(memberVisibility))).publicBlock = publicBlock;
					return;
				}
				if (v_methods.empty() && functions.empty() && !p_parser.atKeyword(KMt) && !p_parser.atKeyword(KOperator)) {
					parseFields(v_fields, std::move(memberVisibility), publicBlock);
					return;
				}
				v_methods.emplace_back(parseMethod(std::move(memberVisibility), /*allowIntrinsic=*/false)).publicBlock = publicBlock;
			};
			p_parser.p_delimitedParser.braces([&] { p_parser.parseDeclarationItems(/*braced=*/true, parseItem); });
		}
		const TokenSpan ts_span = TokenSpan::spanThrough((visibility ? *visibility : keyword).getSpan(), p_parser.previous().getSpan());
		return { keyword,
		         t_name,
		         std::move(v_fields),
		         std::move(visibility),
		         ts_span,
		         std::move(v_methods),
		         std::move(opt_typeParameters),
		         std::move(v_nestedTypes),
		         std::move(functions),
		         std::move(constants) };
	}

	void StructParser::parseFields (std::vector<StructFieldDeclaration> &fields, std::optional<Token> visibility, const PublicBlockOrigin &publicBlock) const {
		while (true) {
			TypeReference type = p_parser.p_typeParser.parse(/*inCast=*/false, /*allowArrays=*/true);
			const Token   name = p_parser.expect(TokenType::Identifier, "a struct field name");
			fields.push_back({ .type = std::move(type), .name = name, .visibility = std::move(visibility), .publicBlock = publicBlock });
			if (!p_parser.at(OComma)) break;
			p_parser.advance();
			visibility = parseMemberVisibility();
		}
		p_parser.requireSemicolon("struct field list");
	}

	IntrinsicTypeDeclaration StructParser::parseIntrinsic (const Token &keyword, std::optional<Token> visibility, IntrinsicBinding binding) const {
		const Token                  t_name = p_parser.expect(TokenType::Identifier, "an intrinsic type name");
		std::optional<TypeReference> tr_parent;
		const auto                   family = primitiveFamilyForBinding(binding.getId());
		if (p_parser.peek().getOperator() == OColon || (family && numericFamily(*family))) {
			p_parser.expect(OColon);
			tr_parent = p_parser.p_typeParser.parse();
		}
		std::vector<MethodDeclaration> v_methods;
		p_parser.p_delimitedParser.braces([&] {
			while (!p_parser.at(OBraceClose)) {
				v_methods.push_back(parseMethod(parseMemberVisibility(), /*allowIntrinsic=*/true));
			}
		});
		const TokenSpan ts_span = TokenSpan::spanThrough((visibility ? *visibility : keyword).getSpan(), p_parser.previous().getSpan());
		return { t_name, std::move(visibility), ts_span, std::move(binding), std::move(tr_parent), std::move(v_methods) };
	}

	MethodDeclaration StructParser::parseMethod (std::optional<Token> visibility, const bool allowIntrinsic) const {
		if (p_parser.atKeyword(KMt)) {
			return p_parser.p_functionParser.parseMethod(std::move(visibility), std::nullopt, std::nullopt, allowIntrinsic, /*allowTypeParameters=*/true);
		}
		if (p_parser.atKeyword(KOperator)) {
			return p_parser.p_functionParser.parseOperator(std::move(visibility), allowIntrinsic);
		}
		throw cde::SyntaxErrors::expected(std::format("a '{}' or '{}' declaration", toString(KMt), toString(KOperator)), p_parser.peek());
	}

	std::optional<Token> StructParser::parseMemberVisibility () const {
		std::optional<Token> visibility = p_parser.parseVisibility();
		if (p_parser.atKeyword(KFn)) throw cde::SyntaxErrors::functionInType(p_parser.peek());
		return visibility;
	}

}
