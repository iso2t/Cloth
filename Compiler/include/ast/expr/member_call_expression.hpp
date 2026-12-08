// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <utility>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/type/type_reference.hpp>
#include <token/token.hpp>

namespace cloth {

	struct MemberCallExpression : CallExpression {
		ExpressionPtr receiver;

		MemberCallExpression (ExpressionPtr receiver, const Token &name, std::vector<CallArgument> suppliedArguments, TokenSpan span,
		                      std::optional<TypeArgumentList> typeArguments = std::nullopt) :
		    CallExpression(name, std::move(suppliedArguments), std::move(span), std::move(typeArguments)),
		    receiver(std::move(receiver)) {
		}
	};
}
