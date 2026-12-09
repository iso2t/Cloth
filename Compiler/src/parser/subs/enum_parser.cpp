// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/types/Declarations.rst

#include <format>
#include <optional>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <parser/parser.hpp>
#include <parser/subs/delimited_parser.hpp>
#include <parser/subs/enum_parser.hpp>
#include <parser/subs/expression_parser.hpp>
#include <parser/subs/function_parser.hpp>
#include <parser/subs/type_parser.hpp>
#include <token/token.hpp>

namespace cloth {

	EnumDeclaration EnumParser::parse (const Token &keyword, std::optional<Token> visibility) const {
		const Token t_name = p_parser.expect(TokenType::Identifier, "an enum name");
		if (at(OLess)) {
			throw cde::GenericErrors::syntax("Enum type parameters", p_parser.peek());
		}
		std::vector<EnumFieldDeclaration> v_fields;
		if (at(OParenOpen)) {
			v_fields = p_parser.p_delimitedParser.parentheses([this] () -> std::vector<EnumFieldDeclaration> {
				return p_parser.p_delimitedParser.commaSeparated(OParenClose, [this] () -> EnumFieldDeclaration { return parseField(); });
			});
		}

		std::vector<TypeDeclarationPtr>  v_nestedTypes;
		std::vector<EnumCaseDeclaration> v_cases;
		std::vector<MethodDeclaration>   v_methods;
		std::vector<FunctionDeclaration> functions;
		if (!at(OBraceOpen)) {
			throw cde::SyntaxException{ cde::DiagnosticCode::ExpectedToken, "An enum requires a body with at least one case", p_parser.peek().getSpan() };
		}
		const auto parseItem = [&] (const PublicBlockOrigin &publicBlock) {
			if (p_parser.startsTypeDeclaration()) {
				v_nestedTypes.emplace_back(p_parser.parseNestedTypeDeclaration(publicBlock));
				return;
			}
			std::optional<Token> memberVisibility = p_parser.parseVisibility();
			if (v_cases.empty() || (v_methods.empty() && functions.empty() && p_parser.peek().getType() == TokenType::Identifier)) {
				parseCases(v_cases, std::move(memberVisibility), publicBlock);
				return;
			}
			if (p_parser.atKeyword(KFn)) {
				functions.emplace_back(p_parser.p_functionParser.parseFunction(std::move(memberVisibility))).publicBlock = publicBlock;
				return;
			}
			if (p_parser.atKeyword(KMt)) {
				v_methods.push_back(p_parser.p_functionParser.parseMethod(std::move(memberVisibility), std::nullopt, std::nullopt, /*allowIntrinsic=*/false,
				                                                          /*allowTypeParameters=*/true));
			} else if (p_parser.atKeyword(KOperator)) {
				v_methods.push_back(p_parser.p_functionParser.parseOperator(std::move(memberVisibility)));
			} else {
				throw cde::SyntaxErrors::expected(std::format("a '{}', '{}', or '{}' declaration", toString(KFn), toString(KMt), toString(KOperator)),
				                                  p_parser.peek());
			}
			v_methods.back().publicBlock = publicBlock;
		};
		p_parser.p_delimitedParser.braces([&] {
			p_parser.parseDeclarationItems(/*braced=*/true, parseItem);
			if (v_cases.empty()) {
				throw cde::SyntaxErrors::expected("at least one enum case", p_parser.peek());
			}
		});
		const TokenSpan ts_span = TokenSpan::spanThrough((visibility ? *visibility : keyword).getSpan(), p_parser.previous().getSpan());
		return { keyword,
			     t_name,
			     std::move(visibility),
			     std::move(v_fields),
			     std::move(v_cases),
			     std::move(v_methods),
			     ts_span,
			     std::move(v_nestedTypes),
			     std::move(functions) };
	}

	EnumFieldDeclaration EnumParser::parseField () const {
		std::optional<Token> opt_visibility = p_parser.parseVisibility();
		if (!p_parser.atKeyword(KDef)) {
			throw cde::SyntaxErrors::expected(std::format("'{}' for an enum payload field", toString(KDef)), p_parser.peek());
		}
		p_parser.advance();
		TypeReference tr_type =
		    p_parser.p_delimitedParser.angles([this] () -> TypeReference { return p_parser.p_typeParser.parse(/*inCast=*/false, /*allowArrays=*/true); });
		const Token   t_name = p_parser.expect(TokenType::Identifier, "an enum payload field name");
		ExpressionPtr ep_defaultValue;
		if (at(OAssign)) {
			p_parser.advance();
			ep_defaultValue = value();
		}
		return { .name = t_name, .type = std::move(tr_type), .visibility = std::move(opt_visibility), .defaultValue = std::move(ep_defaultValue) };
	}

	void EnumParser::parseCases (std::vector<EnumCaseDeclaration> &cases, std::optional<Token> visibility, const PublicBlockOrigin &publicBlock) const {
		while (true) {
			const Token                name = p_parser.expect(TokenType::Identifier, "an enum case");
			std::vector<ExpressionPtr> values;
			if (at(OParenOpen)) {
				values = p_parser.p_delimitedParser.parentheses([this] () -> std::vector<ExpressionPtr> {
					return p_parser.p_delimitedParser.commaSeparated(OParenClose, [this] () -> ExpressionPtr { return value(); });
				});
			}
			cases.push_back({ .name = name, .values = std::move(values), .visibility = std::move(visibility), .publicBlock = publicBlock });
			if (!at(OComma)) break;
			p_parser.advance();
			visibility = p_parser.parseVisibility();
		}
		p_parser.requireSemicolon("enum case list");
	}

	ExpressionPtr EnumParser::value () const {
		return p_parser.p_functionParser.inBody([this] () -> ExpressionPtr { return p_parser.p_expressionParser.parseExpression(); });
	}

	bool EnumParser::at (const Operator op) const {
		return p_parser.peek().getLexeme() == toString(op);
	}

}
