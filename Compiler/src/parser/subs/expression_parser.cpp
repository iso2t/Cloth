// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Operators.rst
// See Documentation/language/objects/States.rst

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <parser/parser.hpp>
#include <parser/subs/delimited_parser.hpp>
#include <parser/subs/expression_parser.hpp>
#include <parser/subs/if_parser.hpp>
#include <parser/subs/type_parser.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>
#include <util/utf8.hpp>

namespace cloth {

	namespace {

		char decodeEscape (const char escaped) {
			switch (escaped) {
				case 'n':
					return '\n';
				case 'r':
					return '\r';
				case 't':
					return '\t';
				case '0':
					return '\0';
				default:
					return escaped; // The lexer validates the escaped quote or backslash.
			}
		}

		char32_t decodeCharacter (const Token &token) {
			const std::string_view s_lexeme   = token.getLexeme();
			const std::size_t      st_quote   = toString(OQuotation).size();
			const std::string_view s_contents = s_lexeme.substr(st_quote, s_lexeme.size() - 2 * st_quote);
			if (s_contents.starts_with('\\')) {
				return static_cast<unsigned char>(decodeEscape(s_contents.at(1)));
			}

			const std::size_t st_length = utf8ScalarLength(s_contents);
			if (st_length == 0) {
				throw cde::SyntaxErrors::expression(token);
			}
			return utf8ScalarValue(s_contents.substr(0, st_length));
		}

		std::string collapseInterpolationBraces (std::string_view contents) {
			const std::string_view s_open  = toString(OBraceOpen);
			const std::string_view s_close = toString(OBraceClose);
			std::string            s_result;
			s_result.reserve(contents.size());
			while (!contents.empty()) {
				if (const std::string_view s_brace = contents.starts_with(s_open) ? s_open : s_close;
				    contents.starts_with(s_brace) && contents.substr(s_brace.size()).starts_with(s_brace)) {
					s_result += s_brace;
					contents.remove_prefix(2 * s_brace.size());
				} else {
					s_result.push_back(contents.front());
					contents.remove_prefix(1);
				}
			}
			return s_result;
		}
	}

	const std::unordered_map<Operator, ExpressionParser::OperatorPrecedence> ExpressionParser::BINARY_OPERATORS = {
		{ OElvis, { .precedence = 0, .associativity = RIGHT } },
		{ OOr, { .precedence = 1 } },
		{ OAnd, { .precedence = 2 } },
		{ OPipe, { .precedence = 3 } },
		{ OCaret, { .precedence = 4 } },
		{ OAmpersand, { .precedence = 5 } },
		{ OEqual, { .precedence = 6 } },
		{ ONotEqual, { .precedence = 6 } },
		{ OIdentity, { .precedence = 6 } },
		{ OColon, { .precedence = TYPE_CHECK_PRECEDENCE } },
		{ OLess, { .precedence = 7 } },
		{ OGreater, { .precedence = 7 } },
		{ OLessEqual, { .precedence = 7 } },
		{ OGreaterEqual, { .precedence = 7 } },
		{ OShiftLeft, { .precedence = 9 } },
		{ OShiftRight, { .precedence = 9 } },
		{ OPlus, { .precedence = 11 } },
		{ OMinus, { .precedence = 11 } },
		{ OMul, { .precedence = 20 } },
		{ ODiv, { .precedence = 20 } },
		{ OMod, { .precedence = 20 } },
		{ OMulMul, { .precedence = POWER_PRECEDENCE, .associativity = RIGHT } },
	};

	ExpressionPtr ExpressionParser::parseExpression (const int minimumPrecedence, const bool stopAtAssignment, const bool stopAtRange,
	                                                 const bool allowWhileTrailer) {
		return parseInfix(parseUnary(stopAtRange, allowWhileTrailer), minimumPrecedence, stopAtAssignment, stopAtRange, allowWhileTrailer);
	}

	ExpressionPtr ExpressionParser::continueFromPrimary (ExpressionPtr primary, const bool allowWhileTrailer) {
		return parseInfix(parsePostfix(std::move(primary)), 0, /*stopAtAssignment=*/false, /*stopAtRange=*/false, allowWhileTrailer);
	}

	ExpressionPtr ExpressionParser::parseInfix (ExpressionPtr initial, const int minimumPrecedence, const bool stopAtAssignment, const bool stopAtRange,
	                                            const bool allowWhileTrailer) {
		ExpressionPtr ep_left = std::move(initial);
		while (true) {
			const Token        t_operator = p_parser.peekOperator();
			const std::string &s_operator = t_operator.getLexeme();
			if (stopAtAssignment && Parser::ASSIGNMENT_OPERATORS.contains(s_operator)) {
				break;
			}
			if (t_operator.getType() == TokenType::Keyword && s_operator == toString(KIs)) {
				if (TYPE_CHECK_PRECEDENCE < minimumPrecedence) {
					break;
				}
				p_parser.advance();
				ep_left = parseTypeCheck(std::move(ep_left), t_operator, stopAtRange, allowWhileTrailer);
				continue;
			}
			if (t_operator.getType() != TokenType::Operator) {
				break;
			}

			const Operator o_kind    = t_operator.getOperator();
			const bool     b_isRange = o_kind == ORange || o_kind == ORangeInclusive;
			// The loop parser consumes an outer range delimiter.
			if ((stopAtRange && b_isRange) || o_kind == OParenClose || o_kind == OBraceClose || o_kind == OBracketClose || o_kind == OComma ||
			    o_kind == OSemicolon) {
				break;
			}
			if (o_kind == OPointerRight || o_kind == OPointerLeft) {
				if (CAST_PRECEDENCE < minimumPrecedence) {
					break;
				}
				p_parser.advance();
				ep_left = parseArrowTarget(std::move(ep_left), t_operator);
				continue;
			}

			const auto it_precedence = BINARY_OPERATORS.find(o_kind);
			if (!b_isRange && it_precedence == BINARY_OPERATORS.end()) {
				throw cde::SyntaxErrors::unsupportedOperator(t_operator);
			}
			const auto [precedence, associativity] = b_isRange ? OperatorPrecedence{ .precedence = 8 } : it_precedence->second;
			if (precedence < minimumPrecedence) {
				break;
			}

			p_parser.consumeOperator(t_operator);
			const int     i_rightPrecedence = associativity == LEFT ? precedence + 1 : precedence;
			ExpressionPtr ep_right          = parseExpression(i_rightPrecedence, /*stopAtAssignment=*/false, stopAtRange, allowWhileTrailer);
			if (o_kind == OElvis) {
				ep_left = std::make_shared<ElvisExpression>(std::move(ep_left), t_operator, std::move(ep_right));
			} else {
				ep_left = std::make_shared<BinaryExpression>(std::move(ep_left), t_operator, std::move(ep_right));
			}
		}
		return ep_left;
	}

	ExpressionPtr ExpressionParser::parseTypeCheck (ExpressionPtr operand, const Token &op, const bool stopAtRange, const bool allowWhileTrailer) {
		// A lower bound can look like a type or state name. Only consume its infix operators
		// when they lead to a range, so a cast after "value is T" still applies to the test.
		const auto inlineRange = [&] (ExpressionPtr first) -> ExpressionPtr {
			if (stopAtRange) return {};
			const int   start = p_parser.i_currentIndex;
			auto        right = parseInfix(std::move(first), TYPE_CHECK_PRECEDENCE + 1, /*stopAtAssignment=*/true, stopAtRange, allowWhileTrailer);
			const auto *range = dynamic_cast<const BinaryExpression *>(right.get());
			if (range && (range->op.getOperator() == ORange || range->op.getOperator() == ORangeInclusive))
				return std::make_shared<BinaryExpression>(std::move(operand), op, std::move(right));
			p_parser.i_currentIndex = start;
			return {};
		};
		const Token        t_target          = p_parser.peek();
		const Token        t_next            = p_parser.peek(1);
		const std::string &s_next            = t_next.getLexeme();
		const bool         b_hasValuePostfix = s_next == toString(OParenOpen) || s_next == toString(ODot) || s_next == toString(OSafeDot) ||
		                                       s_next == toString(OColonColon) || s_next == toString(OBracketOpen);
		const bool    b_valueTarget = at(OParenOpen) || isImplicitBinding(t_target) || p_parser.atKeyword(KIf) ||
		                              t_target.getType() == TokenType::IntegerLiteral || t_target.getType() == TokenType::FloatingPointLiteral ||
		                              isNumericPrefix(t_target.getOperator()) || at(OMul) || at(OMulMul) ||
		                              (t_target.getType() == TokenType::Identifier && (b_hasValuePostfix || p_parser.p_typeParser.startsCallTypeArguments()));
		ExpressionPtr ep_right;
		if (!b_valueTarget || p_parser.p_typeParser.startsNamedTypeCheck() || (p_parser.atKeyword(KSelf) && at(OQuestion, 1))) {
			const int     start     = p_parser.i_currentIndex;
			TypeReference type      = p_parser.p_typeParser.parse(/*inCast=*/true, /*allowArrays=*/true);
			if (!at(OColonColon)) {
				ExpressionPtr candidate = TypeParser::isValueOrTypeName(t_target) ? indexedTypeCandidate(type, start) : nullptr;
				if (candidate || type.getBareIdentifier()) {
					if (auto range = inlineRange(candidate ? candidate : std::make_shared<NameExpression>(t_target))) return range;
				}
				return std::make_shared<TypeCheckExpression>(std::move(operand), op, std::move(type), std::move(candidate));
			}
			ep_right = parsePostfix(std::make_shared<TypeReceiverExpression>(std::move(type)));
		} else {
			ep_right = parseUnary(stopAtRange, allowWhileTrailer);
		}
		if (auto range = inlineRange(ep_right)) return range;
		if (dynamic_cast<const FieldAccessExpression *>(ep_right.get()) || dynamic_cast<const ProviderAccessExpression *>(ep_right.get())) {
			const TokenSpan ts_target = t_target.getSpan();
			// The parser and AST copy tokens. Match the source occurrence of the root.
			auto opt_path = typeNameCandidate(*ep_right, [&t_target, ts_target] (const Token &name, const std::vector<Token> &path) -> bool {
				const Token    &root    = path.empty() ? name : path.front();
				const TokenSpan ts_root = root.getSpan();
				return root.getType() == t_target.getType() && root.getNameKey() == t_target.getNameKey() && ts_root.startLine == ts_target.startLine &&
				       ts_root.startCol == ts_target.startCol && ts_root.endLine == ts_target.endLine && ts_root.endCol == ts_target.endCol;
			});
			if (opt_path) {
				return std::make_shared<TypeCheckExpression>(std::move(operand), op, std::move(*opt_path), std::move(ep_right));
			}
		}
		return std::make_shared<BinaryExpression>(std::move(operand), op, std::move(ep_right));
	}

	ExpressionPtr ExpressionParser::parseArrowTarget (ExpressionPtr receiver, const Token &op) {
		if (op.getOperator() == OPointerLeft) {
			const Token     target = p_parser.expect(TokenType::Identifier, "a state name after '<-'");
			const TokenSpan span   = TokenSpan::spanThrough(receiver->getSpan(), target.getSpan());
			return std::make_shared<StateTransitionExpression>(std::move(receiver), op, target, nullptr, span);
		}
		if (p_parser.peek().getType() != TokenType::Identifier || !at(OParenOpen, 1)) {
			return std::make_shared<CastExpression>(std::move(receiver), op, TypeParser(p_parser).parse(/*inCast=*/true));
		}
		const Token     t_target   = p_parser.advance();
		ExpressionPtr   ep_payload = p_parser.p_delimitedParser.parentheses([this] () -> ExpressionPtr {
			if (at(OParenClose)) {
				return nullptr;
			}
			return parseExpression();
		});
		const TokenSpan ts_span    = TokenSpan::spanThrough(receiver->getSpan(), p_parser.previous().getSpan());
		return std::make_shared<StateTransitionExpression>(std::move(receiver), op, t_target, std::move(ep_payload), ts_span);
	}

	ExpressionPtr ExpressionParser::parseUnary (const bool stopAtRange, const bool allowWhileTrailer) {
		const Token    t_token = p_parser.peek();
		const Operator prefix  = t_token.getOperator();
		if (prefix == OMul || prefix == OAmpersand || prefix == OMulMul) {
			p_parser.advance();
			ExpressionPtr operand = parseUnary(stopAtRange, allowWhileTrailer);
			if (prefix != OMulMul) return std::make_shared<UnaryExpression>(t_token, std::move(operand));
			TokenSpan first = t_token.getSpan(), second = first;
			--first.endCol;
			++second.startCol;
			const std::string star(toString(OMul));
			operand = std::make_shared<UnaryExpression>(Token(star, OMul, second), std::move(operand));
			return std::make_shared<UnaryExpression>(Token(star, OMul, first), std::move(operand));
		}
		if (prefix == ONot || isNumericPrefix(prefix)) {
			p_parser.advance();
			ExpressionPtr ep_operand = prefix == ONot ? parseUnary(stopAtRange, allowWhileTrailer) :
			                                            parseExpression(POWER_PRECEDENCE, /*stopAtAssignment=*/false, stopAtRange, allowWhileTrailer);
			return std::make_shared<UnaryExpression>(t_token, std::move(ep_operand));
		}
		return parsePostfix(parsePrimary(allowWhileTrailer));
	}

	ExpressionPtr ExpressionParser::indexedTypeCandidate (const TypeReference &type, int start) {
		const auto &suffixes = type.getArraySuffixes();
		if (suffixes.empty() || type.getApplication() || type.hasNullability() ||
		    std::ranges::any_of(suffixes, [] (const ParsedArraySuffix &suffix) { return !suffix.extent; }))
			return {};
		// Keep the ordinary subscript expression too. Name lookup decides what Row[2] denotes.
		p_parser.i_currentIndex = start;
		return parsePostfix(std::make_shared<NameExpression>(p_parser.advance()), &type);
	}

	ExpressionPtr ExpressionParser::parsePostfix (ExpressionPtr primary, const TypeReference *indexedType) {
		ExpressionPtr ep_value = std::move(primary);
		while (true) {
			const Token        t_next   = p_parser.peek();
			const std::string &s_lexeme = t_next.getLexeme();
			if (s_lexeme == toString(OBracketOpen)) {
				ExpressionPtr ep_index = p_parser.p_delimitedParser.brackets([this] () -> ExpressionPtr { return parseExpression(); });
				if (indexedType && !at(OBracketOpen))
					return std::make_shared<IndexedTypeReceiverExpression>(std::move(ep_value), std::move(ep_index), *indexedType);
				const TokenSpan ts_span = TokenSpan::spanThrough(ep_value->getSpan(), p_parser.previous().getSpan());
				ep_value                = std::make_shared<IndexExpression>(std::move(ep_value), std::move(ep_index), ts_span);
			} else if (s_lexeme == toString(ODot)) {
				p_parser.advance();
				ep_value = parseMember(std::move(ep_value));
			} else if (s_lexeme == toString(OSafeDot)) {
				const Token                            t_operator      = p_parser.advance();
				std::shared_ptr<const GuardedReceiver> grp_payload     = std::make_shared<GuardedReceiver>(std::move(ep_value));
				ExpressionPtr                          ep_continuation = parsePostfix(parseMember(grp_payload));
				return std::make_shared<GuardedAccessExpression>(t_operator, std::move(grp_payload), std::move(ep_continuation));
			} else if (s_lexeme == toString(OColonColon)) {
				p_parser.advance();
				ep_value = parseDoubleColon(std::move(ep_value));
			} else {
				return ep_value;
			}
		}
	}

	ExpressionPtr ExpressionParser::parseMember (ExpressionPtr receiver) {
		const bool                      b_genericCall     = p_parser.p_typeParser.startsCallTypeArguments();
		const Token                     t_name            = p_parser.expect(TokenType::Identifier, "a member name");
		std::optional<TypeArgumentList> opt_typeArguments = b_genericCall ? std::make_optional(p_parser.p_typeParser.arguments()) : std::nullopt;
		if (!at(OParenOpen)) {
			return std::make_shared<FieldAccessExpression>(std::move(receiver), t_name);
		}
		std::vector<CallArgument> v_arguments = parseArgumentList();
		const TokenSpan           ts_span     = TokenSpan::spanThrough(receiver->getSpan(), p_parser.previous().getSpan());
		return std::make_shared<MemberCallExpression>(std::move(receiver), t_name, std::move(v_arguments), ts_span, std::move(opt_typeArguments));
	}

	ExpressionPtr ExpressionParser::parseDoubleColon (ExpressionPtr receiver) {
		if (p_parser.atKeyword(KNew)) {
			if (const auto *name = dynamic_cast<const NameExpression *>(receiver.get()); name && name->name.getLexeme() == toString(KSelf))
				receiver = std::make_shared<TypeReceiverExpression>(TypeReference(name->name));
			const Token               t_keyword   = p_parser.advance();
			std::vector<CallArgument> v_arguments = at(OParenOpen) ? parseArgumentList() : std::vector<CallArgument>{};
			const TokenSpan           ts_span     = TokenSpan::spanThrough(receiver->getSpan(), p_parser.previous().getSpan());
			return std::make_shared<ClassCreationExpression>(std::move(receiver), t_keyword, std::move(v_arguments), ts_span);
		}
		if (p_parser.atKeyword(KDelete)) {
			return std::make_shared<ClassDeletionExpression>(std::move(receiver), p_parser.advance());
		}
		const bool                      b_genericCall     = p_parser.p_typeParser.startsCallTypeArguments();
		const Token                     t_name            = p_parser.expect(TokenType::Identifier, "a provider, state method, or imported declaration name");
		std::optional<TypeArgumentList> opt_typeArguments = b_genericCall ? std::make_optional(p_parser.p_typeParser.arguments()) : std::nullopt;
		if (!at(OParenOpen)) {
			return std::make_shared<ProviderAccessExpression>(std::move(receiver), t_name);
		}
		std::vector<CallArgument> v_arguments = parseArgumentList();
		const TokenSpan           ts_span     = TokenSpan::spanThrough(receiver->getSpan(), p_parser.previous().getSpan());
		return std::make_shared<ScopedCallExpression>(std::move(receiver), t_name, std::move(v_arguments), ts_span, std::move(opt_typeArguments));
	}

	ExpressionPtr ExpressionParser::parsePrimary (const bool allowWhileTrailer) {
		const Token t_token = p_parser.peek();
		if (p_parser.p_typeParser.startsNamedTypeReceiver()) {
			const int     start = p_parser.i_currentIndex;
			TypeReference type  = p_parser.p_typeParser.parse(/*inCast=*/false, /*allowArrays=*/true);
			if (auto candidate = indexedTypeCandidate(type, start)) return candidate;
			return std::make_shared<TypeReceiverExpression>(std::move(type));
		}

		const std::string &s_lexeme = t_token.getLexeme();
		switch (t_token.getType()) {
			case TokenType::Keyword: {
				if (p_parser.atKeyword(KNew)) {
					p_parser.advance();
					ExpressionPtr initializer = p_parser.p_delimitedParser.parentheses([this] { return parseExpression(); });
					return std::make_shared<HeapAllocationExpression>(std::move(initializer),
					                                                  TokenSpan::spanThrough(t_token.getSpan(), p_parser.previous().getSpan()));
				}
				if (TypeParser::startsTypeReceiver(t_token)) {
					return std::make_shared<TypeReceiverExpression>(TypeParser(p_parser).parse(/*inCast=*/false, /*allowArrays=*/true));
				}
				if (s_lexeme == toString(KIf)) {
					return std::make_shared<IfExpression>(p_parser.p_ifParser.parseIf(allowWhileTrailer));
				}
				if (s_lexeme == toString(KNull)) {
					p_parser.advance();
					return std::make_shared<NullLiteral>(t_token.getSpan());
				}
				if (const bool b_true = s_lexeme == toString(KTrue); b_true || s_lexeme == toString(KFalse)) {
					p_parser.advance();
					return std::make_shared<BooleanLiteral>(b_true, t_token.getSpan());
				}
				if (isImplicitBinding(t_token)) {
					return std::make_shared<NameExpression>(p_parser.advance());
				}
				break;
			}
			case TokenType::Operator:
				if (s_lexeme == toString(OBracketOpen)) {
					std::vector<ExpressionPtr> v_elements = p_parser.p_delimitedParser.brackets([this] () -> std::vector<ExpressionPtr> {
						return p_parser.p_delimitedParser.commaSeparated(OBracketClose, [this] () -> ExpressionPtr { return parseExpression(); });
					});
					return std::make_shared<ArrayLiteral>(std::move(v_elements), TokenSpan::spanThrough(t_token.getSpan(), p_parser.previous().getSpan()));
				}
				if (s_lexeme == toString(OBraceOpen)) {
					std::vector<ExpressionPtr> v_fields = p_parser.p_delimitedParser.braces([this] () -> std::vector<ExpressionPtr> {
						return p_parser.p_delimitedParser.commaSeparated(OBraceClose, [this] () -> ExpressionPtr { return parseExpression(); });
					});
					return std::make_shared<StructLiteral>(std::move(v_fields), TokenSpan::spanThrough(t_token.getSpan(), p_parser.previous().getSpan()));
				}
				if (s_lexeme == toString(OParenOpen)) {
					return p_parser.p_delimitedParser.parentheses([this] () -> ExpressionPtr { return parseExpression(); });
				}
				break;
			case TokenType::Identifier: {
				const bool                      b_genericCall     = p_parser.p_typeParser.startsCallTypeArguments();
				const Token                     t_name            = p_parser.advance();
				std::optional<TypeArgumentList> opt_typeArguments = b_genericCall ? std::make_optional(p_parser.p_typeParser.arguments()) : std::nullopt;
				if (!at(OParenOpen)) {
					return std::make_shared<NameExpression>(t_name);
				}
				std::vector<CallArgument> v_arguments = parseArgumentList();
				const TokenSpan           ts_span     = TokenSpan::spanThrough(t_name.getSpan(), p_parser.previous().getSpan());
				return std::make_shared<CallExpression>(t_name, std::move(v_arguments), ts_span, std::move(opt_typeArguments));
			}
			case TokenType::StringLiteral:
			case TokenType::RawStringLiteral:
			case TokenType::InterpolationStart:
				return parseString();
			case TokenType::CharacterLiteral:
				p_parser.advance();
				return std::make_shared<CharacterLiteral>(decodeCharacter(t_token), t_token.getSpan());
			case TokenType::IntegerLiteral:
				p_parser.advance();
				return std::make_shared<IntegerLiteral>(integerLiteralValue(t_token), t_token);
			case TokenType::FloatingPointLiteral:
				p_parser.advance();
				return std::make_shared<FloatingPointLiteral>(floatingLiteralText(t_token), t_token);
			default:
				break;
		}
		throw cde::SyntaxErrors::expression(t_token);
	}

	std::vector<CallArgument> ExpressionParser::parseArgumentList () {
		return p_parser.p_delimitedParser.parentheses([this] () -> std::vector<CallArgument> { return parseArguments(); });
	}

	std::vector<CallArgument> ExpressionParser::parseArguments () {
		return p_parser.p_delimitedParser.commaSeparated(OParenClose, [this] () -> CallArgument {
			std::optional<Token> opt_label;
			std::optional<Token> opt_equals;
			if (p_parser.peek().getType() == TokenType::Identifier && at(OAssign, 1)) {
				opt_label  = p_parser.advance();
				opt_equals = p_parser.advance();
			}
			return { .expression = parseExpression(), .label = std::move(opt_label), .equals = std::move(opt_equals) };
		});
	}

	ExpressionPtr ExpressionParser::parseString () {
		const TokenSpan                opening = p_parser.peek().getSpan();
		std::vector<ExpressionPtr>     v_parts;
		std::shared_ptr<StringLiteral> segment;
		bool                           interpolated = false;

		const auto append = [&] (std::string text, const TokenSpan &span) {
			if (segment) {
				segment->value += text;
				segment->span = TokenSpan::spanThrough(segment->span, span);
			} else
				segment = std::make_shared<StringLiteral>(std::move(text), span);
		};
		while (true) {
			const TokenType type = p_parser.peek().getType();
			if (type == TokenType::StringLiteral || type == TokenType::RawStringLiteral) {
				const Token            token  = p_parser.advance();
				const bool             raw    = type == TokenType::RawStringLiteral;
				const std::size_t      quotes = raw ? rawStringDelimiter().size() : toString(ODoubleQuotation).size();
				const std::string_view text   = std::string_view(token.getLexeme()).substr(quotes, token.getLexeme().size() - 2 * quotes);
				append(raw ? std::string(text) : decodeString(text), token.getSpan());
				continue;
			}
			if (type != TokenType::InterpolationStart) break;
			interpolated = true;
			p_parser.advance();
			while (true) {
				const Token text = p_parser.expect(TokenType::StringSegment, "string text");
				append(decodeString(collapseInterpolationBraces(text.getLexeme())), text.getSpan());
				if (p_parser.peek().getType() == TokenType::InterpolationEnd) break;
				p_parser.expect(TokenType::InterpolationOpen, std::format("'{}' before an interpolated expression", toString(OBraceOpen)));
				v_parts.push_back(std::move(segment));
				v_parts.push_back(parseExpression());
				p_parser.expect(TokenType::InterpolationClose, std::format("'{}' after an interpolated expression", toString(OBraceClose)));
			}
			p_parser.advance();
		}
		if (!interpolated) return segment;
		v_parts.push_back(std::move(segment));
		return std::make_shared<InterpolatedString>(std::move(v_parts), TokenSpan::spanThrough(opening, p_parser.previous().getSpan()));
	}

	std::string ExpressionParser::decodeString (const std::string_view contents) {
		std::string s_result;
		s_result.reserve(contents.size());
		for (std::size_t st_index = 0; st_index < contents.size();) {
			const char c_character = contents[st_index++];
			s_result.push_back(c_character == '\\' ? decodeEscape(contents.at(st_index++)) : c_character);
		}
		return s_result;
	}

	bool ExpressionParser::isImplicitBinding (const Token &token) const {
		return token.getType() == TokenType::Keyword &&
		       (token.getLexeme() == toString(KSelf) || (p_parser.b_inStateBody && token.getLexeme() == toString(KState)));
	}

	bool ExpressionParser::at (const Operator op, const int offset) const {
		return p_parser.peek(offset).getLexeme() == toString(op);
	}

}
