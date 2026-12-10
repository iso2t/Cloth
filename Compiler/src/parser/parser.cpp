// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/statements/ControlFlow.rst
// See Documentation/language/source/Visibility.rst
// See Documentation/language/expressions/Calls.rst

#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeinfo>
#include <unordered_set>
#include <utility>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/function_declaration.hpp>
#include <ast/decl/import_declaration.hpp>
#include <ast/decl/interface_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/source_unit.hpp>
#include <ast/stmt/do_while_statement.hpp>
#include <ast/stmt/for_statement.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/stmt/while_statement.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <parser/parser.hpp>
#include <token/token.hpp>

namespace cloth {

	const std::unordered_set<std::string_view> Parser::ASSIGNMENT_OPERATORS{
		toString(OAssign),    toString(OFinalAssign), toString(OPlusEqual),      toString(OMinusEqual),      toString(OMulEqual),
		toString(ODivEqual),  toString(OModEqual),    toString(OPlusPlus),       toString(OMinusMinus),      toString(OAmpersandEqual),
		toString(OPipeEqual), toString(OCaretEqual),  toString(OShiftLeftEqual), toString(OShiftRightEqual),
	};

	namespace {

		const std::unordered_set UPDATE_OPERATORS{
			toString(OPlusPlus),
			toString(OMinusMinus),
		};

		template <typename Value> class ScopedValue {
		public:
			template <typename Replacement>
			ScopedValue(Value &target, Replacement &&current) : val_target(target), val_previous(std::exchange(target, std::forward<Replacement>(current))) {
			}

			~ScopedValue () {
				val_target = val_previous;
			}

			ScopedValue (const ScopedValue &)           = delete;
			ScopedValue &operator=(const ScopedValue &) = delete;

		private:
			Value &val_target;
			Value  val_previous;
		};

		bool isBlockEnd (const Token &token) {
			return token.getType() == TokenType::EndOfFile || token.getLexeme() == toString(OBraceClose);
		}

	}

	Parser::Parser (std::vector<Token> tokens) : v_tokens(std::move(tokens)) {
		std::erase_if(v_tokens, [] (const Token &token) { return token.getType() == TokenType::NewLine; });
	}

	Token Parser::requireSemicolon (const std::string_view after) {
		if (!at(OSemicolon)) {
			throw cde::SyntaxErrors::missingSemicolon(previous().getSpan(), after);
		}
		return advance();
	}

	bool Parser::consumeEmptyTypeHeader (const std::string_view after) {
		if (at(OBraceOpen)) {
			return false;
		}
		if (!at(OSemicolon)) {
			throw cde::SyntaxErrors::missingSemicolon(previous().getSpan(), after, /*allowBody=*/true);
		}
		advance();
		return true;
	}

	const Token &Parser::peek (const int offset) const {
		if (v_tokens.empty()) {
			throw std::out_of_range("Token stream is empty.");
		}

		const std::int64_t i64_target = static_cast<std::int64_t>(i_currentIndex) + offset;
		if (i64_target < 0 || static_cast<std::uint64_t>(i64_target) >= v_tokens.size()) {
			return v_tokens.back();
		}
		return v_tokens[static_cast<std::size_t>(i64_target)];
	}

	const Token &Parser::previous () const {
		return v_tokens.at(static_cast<std::size_t>(i_currentIndex - 1));
	}

	Token Parser::peekOperator (const int offset) const {
		const Token &first = peek(offset);
		if (first.getOperator() != OGreater) return first;
		// Keep closing angles separate until the grammar expects an infix operator or an update.
		const Token   &next = peek(offset + 1);
		const Operator tail = next.getOperator();
		if ((tail != OGreater && tail != OGreaterEqual) || !first.touches(next)) return first;
		const Operator op = tail == OGreater ? OShiftRight : OShiftRightEqual;
		return { std::string(toString(op)), op, TokenSpan::spanThrough(first.getSpan(), next.getSpan()) };
	}

	void Parser::consumeOperator (const Token &token) {
		if (peek().getOperator() == OGreater && token.getOperator() != OGreater) advance();
		advance();
	}

	Token Parser::advance () {
		Token const t_token = v_tokens.at(static_cast<std::size_t>(i_currentIndex));
		++i_currentIndex;
		return t_token;
	}

	SourceUnit Parser::parse () {
		return parseDeclarations();
	}

	void Parser::parseCInteropTag () {
		advance(); // interop
		expect(OLess);
		const Token language = expect(TokenType::Identifier, "'C'");
		if (language.getLexeme() != "C") throw cde::SyntaxErrors::expected("'C'", language);
		expect(OGreater);
	}

	SourceUnit Parser::parseDeclarations () {
		std::vector<ImportDeclaration> v_imports;
		while (atKeyword(KUsing) || (atKeyword(KPublic) && atKeyword(KUsing, 1))) {
			v_imports.push_back(p_importParser.parse());
		}
		std::optional<Token> preamble;
		if (atKeyword(KInterop)) {
			parseCInteropTag();
			preamble = expect(TokenType::CBlock, "a braced C preamble");
		}
		auto declarations = parseFileItems(false);
		return { .declarations = std::move(declarations), .end = peek().getSpan(), .imports = std::move(v_imports), .cPreamble = std::move(preamble) };
	}

	std::vector<DeclarationPtr> Parser::parseFileItems (bool braced) {
		std::vector<DeclarationPtr> declarations;
		parseDeclarationItems(braced, [&] (const PublicBlockOrigin &publicBlock) {
			if (const int offset = atKeyword(KPublic) ? 1 : 0; atKeyword(KUsing, offset)) {
				throw cde::ImportErrors::outsideHeader(peek(offset));
			}
			rejectMethodOutsideType();
			std::shared_ptr<Declaration> dp_declaration;
			if (startsTypeDeclaration()) {
				dp_declaration = parseTypeDeclaration();
			} else {
				auto visibility = parseVisibility();
				if (peek().getLexeme() == toString(KNamespace)) {
					const Token        keyword = advance();
					std::vector<Token> path{ expect(TokenType::Identifier, "a namespace name") };
					while (at(OColonColon)) {
						advance();
						path.push_back(expect(TokenType::Identifier, "a namespace name after '::'"));
					}
					expect(OBraceOpen);
					auto        children = parseFileItems(true);
					const Token close    = expect(OBraceClose);
					dp_declaration       = std::make_shared<NamespaceDeclaration>(
					    std::move(path), std::move(children), TokenSpan::spanThrough(visibility ? visibility->getSpan() : keyword.getSpan(), close.getSpan()));
				} else if (atKeyword(KConst))
					dp_declaration = std::make_shared<ConstantDeclaration>(parseConstant(std::move(visibility)));
				else
					dp_declaration = std::make_shared<FunctionDeclaration>(p_functionParser.parseFunction(std::move(visibility)));
			}
			dp_declaration->publicBlock = publicBlock;
			declarations.push_back(std::move(dp_declaration));
		});
		return declarations;
	}

	ConstantDeclaration Parser::parseConstant (std::optional<Token> visibility) {
		const Token   keyword = advance();
		TypeReference type    = p_typeParser.parse(/*inCast=*/false, /*allowArrays=*/true);
		const Token   name    = expect(TokenType::Identifier, "a constant name");
		expect(OAssign);
		ExpressionPtr   initializer = p_expressionParser.parseExpression();
		const Token     end         = requireSemicolon("constant declaration");
		const TokenSpan span        = TokenSpan::spanThrough((visibility ? *visibility : keyword).getSpan(), end.getSpan());
		return { std::move(type), name, std::move(initializer), std::move(visibility), span };
	}

	void Parser::parseDeclarationItems (const bool braced, const std::function<void(const PublicBlockOrigin &)> &parseItem) {
		// Each file, namespace or type starts a fresh list. Only braces opened here supply visibility.
		std::vector<PublicBlockOrigin> groups{ nullptr };
		while (peek().getType() != TokenType::EndOfFile) {
			if (atKeyword(KPublic) && at(OBraceOpen, 1)) {
				groups.push_back(std::make_shared<TokenSpan>(advance().getSpan()));
				advance();
			} else if (at(OBraceClose) && groups.back()) {
				advance();
				groups.pop_back();
			} else if (braced && at(OBraceClose)) {
				return;
			} else {
				parseItem(groups.back());
			}
		}
		if (groups.back()) expect(OBraceClose);
	}

	void Parser::parseHeaderFields (const std::function<void(std::optional<Token>, const PublicBlockOrigin &)> &parseField,
	                                const PublicBlockOrigin                                                    &publicBlock) {
		const Operator open  = publicBlock ? OBraceOpen : OParenOpen;
		const Operator close = publicBlock ? OBraceClose : OParenClose;
		if (!at(open)) return;
		p_delimitedParser.parse(open, close, [&] {
			if (at(close)) return;
			while (true) {
				std::optional<Token> visibility = parseVisibility();
				if (visibility && at(OBraceOpen)) {
					parseHeaderFields(parseField, std::make_shared<TokenSpan>(visibility->getSpan()));
				} else {
					parseField(std::move(visibility), publicBlock);
				}
				if (at(close)) return;
				expect(OComma);
			}
		});
	}

	bool Parser::startsTypeDeclaration () {
		int i_offset = atKeyword(KPublic) ? 1 : 0;
		if (atKeyword(KFinal, i_offset)) {
			++i_offset;
		}
		return atKeyword(KTypeDef, i_offset);
	}

	TypeDeclarationPtr Parser::parseNestedTypeDeclaration (const PublicBlockOrigin &publicBlock) {
		const ScopedValue sv_stateBody(b_inStateBody, false);
		auto              tdp_type = std::dynamic_pointer_cast<TypeDeclaration>(parseTypeDeclaration(/*nested=*/true));
		if (!tdp_type) {
			throw std::bad_cast();
		}
		tdp_type->publicBlock = publicBlock;
		return tdp_type;
	}

	std::shared_ptr<Declaration> Parser::parseTypeDeclaration (bool nested) {
		std::optional<Token>            opt_visibility   = parseVisibility();
		std::optional<Token>            opt_finalKeyword = atKeyword(KFinal) ? std::make_optional(advance()) : std::nullopt;
		const Token                     t_keyword        = advance();
		std::optional<TypeReference>    opt_payload;
		std::optional<IntrinsicBinding> opt_intrinsic;
		const Token                     t_kind = p_delimitedParser.angles([&] () -> Token {
            const Token t_start = peek();
            if (atKeyword(KClass)) {
                return advance();
            }
            if (opt_finalKeyword) {
                throw cde::SyntaxErrors::expected(std::format("'{}' as the type declaration kind after '{}'", toString(KClass), toString(KFinal)), t_start);
            }
            if (atKeyword(KStruct) || atKeyword(KEnum) || atKeyword(KInterface)) {
                return advance();
            }
            if (!nested && t_start.getLexeme() == toString(KIntrinsic)) {
                advance();
                opt_intrinsic = IntrinsicBinding{ expect(TokenType::StringLiteral, "a primitive family ID") };
                return t_start;
            }
            if (!nested && atKeyword(KState)) {
                const Token t_state = advance();
                opt_payload = p_delimitedParser.angles([this] () -> TypeReference { return p_typeParser.parse(/*inCast=*/false, /*allowArrays=*/true); });
                return t_state;
            }
            if (nested) {
                throw cde::SyntaxErrors::expected(std::format("'{}', '{}', '{}', or '{}' as the nested type declaration kind", toString(KStruct),
				                                                                  toString(KClass), toString(KEnum), toString(KInterface)),
				                                                      t_start);
            }
            throw cde::SyntaxErrors::expected(std::format("'{}', '{}', '{}', '{}', '{}', or '{}' as the type declaration kind", toString(KStruct),
			                                                                  toString(KClass), toString(KEnum), toString(KInterface), toString(KState), toString(KIntrinsic)),
			                                                      t_start);
        });

		const std::string &s_kind = t_kind.getLexeme();
		if (opt_intrinsic) {
			return std::make_shared<IntrinsicTypeDeclaration>(p_structParser.parseIntrinsic(t_keyword, std::move(opt_visibility), std::move(*opt_intrinsic)));
		}
		if (s_kind == toString(KClass)) {
			return std::make_shared<ClassDeclaration>(p_classParser.parse(t_keyword, std::move(opt_visibility), std::move(opt_finalKeyword)));
		}
		if (s_kind == toString(KEnum)) {
			return std::make_shared<EnumDeclaration>(p_enumParser.parse(t_keyword, std::move(opt_visibility)));
		}
		if (s_kind == toString(KInterface)) {
			return std::make_shared<InterfaceDeclaration>(p_interfaceParser.parse(t_keyword, t_kind, std::move(opt_visibility)));
		}
		if (opt_payload) {
			return std::make_shared<TopLevelStateDeclaration>(
			    p_classParser.parseTopLevelState(t_keyword, t_kind, std::move(opt_visibility), std::move(*opt_payload)));
		}
		return std::make_shared<StructDeclaration>(p_structParser.parse(t_keyword, std::move(opt_visibility)));
	}

	bool Parser::atKeyword (const Keyword keyword, const int offset) {
		const Token &t_offset = peek(offset);
		return t_offset.getType() == TokenType::Keyword && t_offset.getLexeme() == toString(keyword);
	}

	std::optional<Token> Parser::parseVisibility () {
		return atKeyword(KPublic) ? std::make_optional(advance()) : std::nullopt;
	}

	bool Parser::at (const Operator op, const int offset) {
		return peek(offset).getLexeme() == toString(op);
	}

	void Parser::rejectMethodOutsideType () {
		if (const int i_offset = atKeyword(KPublic) ? 1 : 0; atKeyword(KMt, i_offset)) {
			throw cde::SyntaxErrors::methodOutsideType(peek(i_offset));
		}
	}

	BlockBody Parser::parseBlock () {
		const Token               t_opening    = peek();
		std::vector<StatementPtr> v_statements = p_delimitedParser.braces([this] () -> std::vector<StatementPtr> { return parseStatements(); });
		const TokenSpan           ts_span      = TokenSpan::spanThrough(t_opening.getSpan(), previous().getSpan());
		return { .span = ts_span, .statements = std::move(v_statements) };
	}

	std::unique_ptr<Expression> Parser::parseBindingBrace (const bool allowLiteral, const bool allowSingleField,
	                                                       const std::function<std::unique_ptr<FunctionBlockExpression>(BlockBody)> &deferred) {
		bool              hasReturn = false;
		const ScopedValue trackReturns(bindingBraceHasReturn, &hasReturn);
		if (allowLiteral) {
			const Token opening = peek();
			const int   start   = i_currentIndex;
			try {
				auto fields = p_functionParser.inBody([this] {
					return p_delimitedParser.braces(
					    [this] { return p_delimitedParser.commaSeparated(OBraceClose, [this] { return p_expressionParser.parseExpression(); }); });
				});
				if (fields.size() > 1 || (allowSingleField && !hasReturn)) {
					return std::make_unique<StructLiteral>(std::move(fields), TokenSpan::spanThrough(opening.getSpan(), previous().getSpan()));
				}
			} catch (const cde::SyntaxException &) {
				// A statement or an interior semicolon selects a deferred block.
			}
			i_currentIndex = start;
		}
		return deferred(p_functionParser.inBody([this] { return parseBlock(); }));
	}

	ExpressionPtr Parser::parseBindingOptionValue () {
		unsigned depth = 0;
		for (auto index = static_cast<std::size_t>(i_currentIndex); index < v_tokens.size(); ++index) {
			Token         &token = v_tokens[index];
			const Operator op    = token.getOperator();
			if (op == OParenOpen || op == OBracketOpen || op == OBraceOpen || token.getType() == TokenType::InterpolationStart) {
				++depth;
			} else if (op == OParenClose || op == OBracketClose || op == OBraceClose || token.getType() == TokenType::InterpolationEnd) {
				if (depth == 0) break;
				--depth;
			} else if (depth == 0 && op == ODot && index + 2 < v_tokens.size() && v_tokens[index + 1].getType() == TokenType::Identifier &&
			           v_tokens[index + 2].getOperator() == OAssign && v_tokens[index - 1].getSpan().endLine < token.getSpan().startLine) {
				// Expose the physical newline to expression and type lookahead. The option parser consumes the dot afterwards.
				const ScopedValue separator(token, Token("\n", TokenType::NewLine, token.getSpan()));
				return p_expressionParser.parseExpression();
			}
		}
		return p_expressionParser.parseExpression();
	}

	std::vector<StatementPtr> Parser::parseStatements () {
		std::vector<StatementPtr> v_statements;
		while (!isBlockEnd(peek())) {
			const Token first = peek();
			if (isSemiColon(first)) {
				throw cde::SyntaxErrors::expected("a statement", first);
			}
			if (p_bindingParser.startsBinding()) {
				std::vector<StatementPtr> v_bindings = p_bindingParser.parseBindings();
				v_statements.insert(v_statements.end(), std::make_move_iterator(v_bindings.begin()), std::make_move_iterator(v_bindings.end()));
			} else {
				v_statements.push_back(parseStatement());
			}
			finishStatement(first, *v_statements.back());
		}
		return v_statements;
	}

	void Parser::finishStatement (const Token &first, const Statement &last) {
		if (dynamic_cast<const ForStatement *>(&last) || dynamic_cast<const WhileStatement *>(&last) || dynamic_cast<const DoWhileStatement *>(&last)) {
			return;
		}
		if (const auto *expression = dynamic_cast<const ExpressionStatement *>(&last);
		    first.getLexeme() == toString(KIf) && expression && dynamic_cast<const IfExpression *>(expression->expression.get())) {
			return;
		}
		if (dynamic_cast<const ReturnStatement *>(&last)) {
			requireSemicolon("return statement");
		} else {
			requireSemicolon("statement");
		}
	}

	bool Parser::isSemiColon (const Token &token) {
		return token.getType() == TokenType::Operator && token.getLexeme() == toString(OSemicolon);
	}

	StatementPtr Parser::parseStatement (bool allowWhileTrailer, bool singleValue) {
		if (atKeyword(KUsing)) {
			throw cde::ImportErrors::outsideHeader(peek());
		}
		rejectMethodOutsideType();
		if (!singleValue && atKeyword(KIf)) {
			ExpressionPtr expression = std::make_shared<IfExpression>(p_ifParser.parseIf(allowWhileTrailer, /*statement=*/true));
			if (!isSemiColon(previous())) {
				const TokenSpan start = expression->getSpan();
				expression            = p_expressionParser.continueFromPrimary(std::move(expression), allowWhileTrailer);
				expression            = parseResults(std::move(expression), start, allowWhileTrailer);
			}
			return std::make_shared<ExpressionStatement>(std::move(expression));
		}
		if (atKeyword(KFor)) {
			return std::make_shared<ForStatement>(p_forLoopParser.parseFor(allowWhileTrailer));
		}
		if (atKeyword(KWhile)) {
			return std::make_shared<WhileStatement>(p_whileLoopParser.parseWhile(allowWhileTrailer));
		}
		if (atKeyword(KDo)) {
			return std::make_shared<DoWhileStatement>(p_doWhileLoopParser.parseDoWhile());
		}
		if (atKeyword(KBreak) || atKeyword(KContinue)) {
			return std::make_shared<LoopJumpStatement>(advance());
		}
		if (atKeyword(KReturn)) {
			return std::make_shared<ReturnStatement>(returnStatement(allowWhileTrailer));
		}
		if (startsAssignmentList()) {
			std::vector v_targets{ ReceivingTarget::of(advance()) };
			while (at(OComma)) {
				advance();
				v_targets.push_back(parseReceivingTarget(/*assignment=*/true));
			}
			if (at(OFinalAssign)) {
				throw cde::SyntaxErrors::reassignment(peek());
			}
			expect(OAssign);
			return std::make_shared<MultiAssignmentStatement>(std::move(v_targets), parseResults(nullptr, std::nullopt, allowWhileTrailer));
		}

		const Token t_start = peek();
		if (const Token t_operator = peekOperator(1); (t_start.getType() == TokenType::Identifier || atKeyword(KSelf)) &&
		                                              t_operator.getType() == TokenType::Operator && ASSIGNMENT_OPERATORS.contains(t_operator.getLexeme())) {
			const Token t_name = advance();
			if (at(OFinalAssign)) {
				throw cde::SyntaxErrors::reassignment(peek());
			}
			consumeOperator(t_operator);
			if (UPDATE_OPERATORS.contains(t_operator.getLexeme())) {
				return std::make_shared<UpdateStatement>(t_name, t_operator);
			}
			if (t_operator.getLexeme() == toString(OAssign)) {
				return std::make_shared<AssignmentStatement>(t_name, parseResults(nullptr, std::nullopt, allowWhileTrailer));
			}
			ExpressionPtr const ep_right = p_expressionParser.parseExpression(0, /*stopAtAssignment=*/false, /*stopAtRange=*/false, allowWhileTrailer);
			ExpressionPtr       ep_value = compoundExpression(std::make_shared<NameExpression>(t_name), t_operator, ep_right);
			return std::make_shared<AssignmentStatement>(t_name, std::move(ep_value), t_operator);
		}

		ExpressionPtr      ep_expression = p_expressionParser.parseExpression(0, /*stopAtAssignment=*/true, /*stopAtRange=*/false, allowWhileTrailer);
		const Token        t_operator    = peekOperator();
		const std::string &s_operator    = t_operator.getLexeme();
		if (ASSIGNMENT_OPERATORS.contains(s_operator)) {
			const auto *scoped = dynamic_cast<const ProviderAccessExpression *>(ep_expression.get());
			if (scoped && !dynamic_cast<const NameExpression *>(scoped->receiver.get())) throw cde::SyntaxErrors::readOnlyProvider(scoped->name);
			if (s_operator == toString(OFinalAssign)) {
				throw cde::SyntaxErrors::reassignment(t_operator);
			}
			const bool                             b_fieldTarget = scoped || hasFieldTarget(*ep_expression);
			std::shared_ptr<const IndexExpression> iep_index     = std::dynamic_pointer_cast<const IndexExpression>(ep_expression);
			const bool                             indirect      = isDereference(*ep_expression) || dynamic_cast<const CallExpression *>(ep_expression.get());
			if (!b_fieldTarget && !iep_index && !indirect) {
				throw cde::SyntaxErrors::expected("a writable assignment target", t_operator);
			}
			consumeOperator(t_operator);
			ExpressionPtr ep_value;
			if (s_operator == toString(OAssign)) {
				ep_value = parseResults(nullptr, std::nullopt, allowWhileTrailer);
			} else if (!UPDATE_OPERATORS.contains(s_operator)) {
				ep_value = p_expressionParser.parseExpression(0, /*stopAtAssignment=*/false, /*stopAtRange=*/false, allowWhileTrailer);
			}
			if (indirect) return std::make_shared<IndirectWriteStatement>(std::move(ep_expression), t_operator, std::move(ep_value));
			if (b_fieldTarget) {
				return std::make_shared<FieldWriteStatement>(std::move(ep_expression), t_operator, std::move(ep_value));
			}
			return std::make_shared<ElementAssignmentStatement>(std::move(iep_index), t_operator, std::move(ep_value));
		}
		// In a value arm, the surrounding call, literal, or result list owns the next comma.
		if (!singleValue) {
			ep_expression = parseResults(std::move(ep_expression), t_start.getSpan(), allowWhileTrailer);
		}
		return std::make_shared<ExpressionStatement>(std::move(ep_expression));
	}

	BlockBody Parser::parseUnbracedBody (const bool allowWhileTrailer, const bool valueArm) {
		const Token               t_start = peek();
		std::vector<StatementPtr> v_statements;
		if (p_bindingParser.startsBinding()) {
			v_statements = p_bindingParser.parseBindings(allowWhileTrailer);
		} else {
			v_statements.push_back(parseStatement(allowWhileTrailer, valueArm));
		}
		const TokenSpan ts_span = TokenSpan::spanThrough(t_start.getSpan(), previousStatementEnd());
		if (!valueArm || !dynamic_cast<const ExpressionStatement *>(v_statements.back().get())) {
			finishStatement(t_start, *v_statements.back());
		}
		return { .span = ts_span, .statements = std::move(v_statements) };
	}

	TokenSpan Parser::previousStatementEnd () const {
		int i_index = i_currentIndex - 1;
		while (isSemiColon(v_tokens.at(static_cast<std::size_t>(i_index)))) {
			--i_index;
		}
		return v_tokens.at(static_cast<std::size_t>(i_index)).getSpan();
	}

	ReturnStatement Parser::returnStatement (const bool allowWhileTrailer) {
		if (!b_inFnBody) {
			throw cde::SyntaxErrors::expected(std::format("a {} inside a function body", toString(KReturn)), peek());
		}
		if (bindingBraceHasReturn) {
			*bindingBraceHasReturn = true;
		}
		const Token     t_keyword = advance();
		const Token     t_next    = peek();
		const bool      b_bare    = isSemiColon(t_next) || isBlockEnd(t_next) || atKeyword(KElse) || (allowWhileTrailer && atKeyword(KWhile));
		ExpressionPtr   ep_value  = b_bare ? nullptr : parseResults(nullptr, std::nullopt, allowWhileTrailer);
		const TokenSpan ts_span   = TokenSpan::spanThrough(t_keyword.getSpan(), previousStatementEnd());
		return { t_keyword, std::move(ep_value), ts_span };
	}

	bool Parser::startsAssignmentList () {
		if (!isReceivingTarget(peek(), /*assignment=*/true)) {
			return false;
		}
		int i_offset = 1;
		while (at(OComma, i_offset)) {
			if (!isReceivingTarget(peek(i_offset + 1), /*assignment=*/true)) {
				return false;
			}
			i_offset += 2;
		}
		return (i_offset > 1 || at(OUnderscore)) && (at(OAssign, i_offset) || at(OFinalAssign, i_offset));
	}

	bool Parser::isReceivingTarget (const Token &token, const bool assignment) {
		switch (token.getType()) {
			case TokenType::Identifier:
				return true;
			case TokenType::Operator:
				return token.getLexeme() == toString(OUnderscore);
			case TokenType::Keyword:
				return assignment && token.getLexeme() == toString(KSelf);
			default:
				return false;
		}
	}

	ReceivingTarget Parser::parseReceivingTarget (const bool assignment) {
		if (const Token t_token = peek(); !isReceivingTarget(t_token, assignment)) {
			throw cde::SyntaxErrors::expected(std::format("a binding or assignment target name or '{}'", toString(OUnderscore)), t_token);
		}
		return ReceivingTarget::of(advance());
	}

	ExpressionPtr Parser::parseResults (ExpressionPtr first, const std::optional<TokenSpan> &start, const bool allowWhileTrailer) {
		const TokenSpan ts_start   = start ? *start : first ? first->getSpan() : peek().getSpan();
		ExpressionPtr   ep_initial = first ? std::move(first) :
		                                     p_expressionParser.parseExpression(0, /*stopAtAssignment=*/false, /*stopAtRange=*/false, allowWhileTrailer);
		if (!at(OComma)) {
			return ep_initial;
		}
		std::vector<ExpressionPtr> v_values;
		v_values.push_back(std::move(ep_initial));
		while (at(OComma)) {
			advance();
			v_values.push_back(p_expressionParser.parseExpression(0, /*stopAtAssignment=*/false, /*stopAtRange=*/false, allowWhileTrailer));
		}
		const TokenSpan ts_span = TokenSpan::spanThrough(ts_start, previousStatementEnd());
		return std::make_shared<ResultListExpression>(std::move(v_values), ts_span);
	}

	std::vector<TypeReference> Parser::parseTypeList (bool storageTypes) {
		if (!at(OLess)) {
			return {};
		}
		return p_delimitedParser.angles([this, storageTypes] {
			const auto                 parseType = [&] { return storageTypes ? p_typeParser.parseStorageType() : p_typeParser.parse(false, true); };
			std::vector<TypeReference> types{ parseType() };
			while (at(OComma)) {
				advance();
				types.push_back(parseType());
			}
			return types;
		});
	}

	Token Parser::expect (const TokenType type, const std::string &description) {
		if (const Token &t_token = peek(); t_token.getType() != type) {
			throw cde::SyntaxErrors::expected(std::move(description), t_token);
		}
		return advance();
	}

	Token Parser::expect (const Operator op) {
		if (const Token &t_token = peek(); t_token.getType() != TokenType::Operator || t_token.getLexeme() != toString(op)) {
			throw cde::SyntaxErrors::expected(std::format("'{}'", toString(op)), t_token);
		}
		return advance();
	}

} // namespace cloth
