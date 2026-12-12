// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Operators.rst

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/type/type_reference.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	namespace {
		Token keywordToken (Keyword keyword, const TokenSpan &span) {
			return { std::string(toString(keyword)), TokenType::Keyword, span };
		}

		Token operatorToken (Operator op, const TokenSpan &span) {
			return { std::string(toString(op)), op, span };
		}

		std::shared_ptr<const MethodDeclaration> makeStructEquality (const StructDeclaration &structure) {
			const TokenSpan span = structure.name.getSpan();
			const Token     peer("$peer", TokenType::Identifier, span);
			BlockBody       body{ .span = structure.span };
			for (const StructFieldDeclaration &field : structure.fields) {
				const TokenSpan at         = field.name.getSpan();
				auto            left       = std::make_shared<FieldAccessExpression>(std::make_shared<NameExpression>(keywordToken(KSelf, at)), field.name);
				auto            right      = std::make_shared<FieldAccessExpression>(std::make_shared<NameExpression>(peer), field.name);
				auto            comparison = std::make_shared<BinaryExpression>(std::move(left), operatorToken(OEqual, at), std::move(right));
				auto            mismatch   = std::make_shared<UnaryExpression>(operatorToken(ONot, at), std::move(comparison));
				auto            stop       = std::make_shared<ReturnStatement>(keywordToken(KReturn, at), std::make_shared<BooleanLiteral>(false, at));
				std::vector<ConditionalBranch> branches{ { .condition = std::move(mismatch), .statements = { std::move(stop) }, .span = at } };
				body.statements.push_back(
				    std::make_shared<ExpressionStatement>(std::make_shared<IfExpression>(keywordToken(KIf, at), std::move(branches), std::nullopt, at)));
			}
			body.statements.push_back(std::make_shared<ReturnStatement>(keywordToken(KReturn, span), std::make_shared<BooleanLiteral>(true, span)));
			std::vector<ParameterDeclaration> parameters{ { .type = TypeReference(structure.name), .name = peer, .span = span } };
			return std::make_shared<MethodDeclaration>(keywordToken(KOperator, span), operatorToken(OEqual, span), std::vector<TypeReference>{},
			                                           std::move(parameters), FunctionBody{ .value = std::move(body) }, keywordToken(KPublic, span),
			                                           OperatorMember{ .selector = {}, .rightReceiver = false, .provider = false });
		}
	}

	OperatorSelection Analyzer::derivedEquality (const ResolvedType &type, const Symbol &context, const TokenSpan &where) {
		const Symbol &owner = *type.declaration;
		auto          found = program.structEqualities.find(&owner);
		if (found == program.structEqualities.end()) {
			auto   method = makeStructEquality(*asStruct(&owner));
			Symbol symbol{ .kind        = SymbolKind::Operator,
			               .visibility  = Visibility::Public,
			               .name        = method->name,
			               .declaration = static_cast<const CallableSignature *>(method.get()),
			               .members     = {} };
			found = program.structEqualities.emplace(&owner, DerivedStructEquality{ .declaration = std::move(method), .symbol = std::move(symbol) }).first;
			const Symbol &comparison = found->second.symbol;
			auto         &signature  = program.declarations
			                               .emplace(&comparison, DeclarationInfo{ .file               = declarations.at(&owner).file,
			                                                                      .owner              = &owner,
			                                                                      .enclosingNamespace = declarations.at(&owner).enclosingNamespace,
			                                                                      .parameters         = { ownerType(owner) },
			                                                                      .returns            = { ResolvedType(KBoolean) } })
			                               .first->second;
			// Bind the open body even when the first use is in a closed specialization.
			const InstanceWork *previous = std::exchange(iw_active, nullptr);
			try {
				BodyChecker checker(*this, comparison, program, {}, signature);
				checker.resolveDeclarationNames();
				BodyChecker(*this, comparison, program, {}, signature).check();
			} catch (...) {
				iw_active = previous;
				throw;
			}
			iw_active = previous;
		}
		const Symbol &comparison = found->second.symbol;
		return { .symbol = &comparison, .instance = useCallable(comparison, argumentsOf(type), context, where) };
	}
}
