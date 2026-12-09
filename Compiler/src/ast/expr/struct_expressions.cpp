// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <token/token.hpp>

namespace cloth {

	std::vector<Token> scopePath (const Expression &expression) {
		std::vector<Token> path;
		const Expression  *part = &expression;
		while (const auto *access = dynamic_cast<const ProviderAccessExpression *>(part)) {
			path.push_back(access->name);
			part = access->receiver.get();
		}
		const auto *base = dynamic_cast<const NameExpression *>(part);
		if (!base || base->name.getType() != TokenType::Identifier) return {};
		path.push_back(base->name);
		std::ranges::reverse(path);
		return path;
	}

	std::optional<TypeReference> typeNameCandidate (const Expression                                                     &expression,
	                                                const std::function<bool(const Token &, const std::vector<Token> &)> &acceptRoot) {
		const Expression          *e_target = &expression;
		std::vector<const Token *> v_suffixes;
		while (const auto *const fa_field = dynamic_cast<const FieldAccessExpression *>(e_target)) {
			v_suffixes.push_back(&fa_field->name);
			e_target = fa_field->receiver.get();
		}

		auto qualifiers = scopePath(*e_target);
		if (qualifiers.empty()) return {};
		const Token root = std::move(qualifiers.back());
		qualifiers.pop_back();
		if (!acceptRoot(root, qualifiers)) return {};

		std::string s_spelling = root.getLexeme();
		for (std::size_t st_remaining = v_suffixes.size(); st_remaining != 0; --st_remaining) {
			s_spelling += toString(ODot);
			s_spelling += v_suffixes[st_remaining - 1]->getLexeme();
		}
		TypeReference type(v_suffixes.empty() ?
		                       root :
		                       Token(std::move(s_spelling), TokenType::Identifier, TokenSpan::spanThrough(root.getSpan(), v_suffixes.front()->getSpan())));
		type.qualifyWith(std::move(qualifiers));
		return type;
	}

	bool hasFieldTarget (const Expression &expression) {
		const Expression *e_target = &expression;
		while (const auto *const ie_index = dynamic_cast<const IndexExpression *>(e_target)) {
			e_target = ie_index->array.get();
		}
		return dynamic_cast<const FieldAccessExpression *>(e_target) != nullptr;
	}

}
