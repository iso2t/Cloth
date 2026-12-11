// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/type/type_reference.hpp>
#include <token/token.hpp>

namespace cloth {

	struct StructLiteral : Expression {
		std::vector<ExpressionPtr> fields;
		TokenSpan                  span;

		StructLiteral (std::vector<ExpressionPtr> fields, TokenSpan span) : fields(std::move(fields)), span(std::move(span)) {
		}

		[[nodiscard]] TokenSpan getSpan () const override {
			return span;
		}
	};

	struct FieldAccessExpression : Expression {
		ExpressionPtr receiver;
		Token         name;

		FieldAccessExpression (ExpressionPtr receiver, const Token &name) : receiver(std::move(receiver)), name(name) {
		}

		[[nodiscard]] TokenSpan getSpan () const override {
			return TokenSpan::spanThrough(receiver->getSpan(), name.getSpan());
		}
	};

	std::vector<Token>           scopePath (const Expression &expression);
	std::optional<TypeReference> typeNameCandidate (const Expression                                                     &expression,
	                                                const std::function<bool(const Token &, const std::vector<Token> &)> &acceptRoot);
	bool                         hasFieldTarget (const Expression &expression);

}
