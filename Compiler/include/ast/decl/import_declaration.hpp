// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <token/token.hpp>

namespace cloth {

	struct ImportPath {
		std::optional<Token> root;
		std::vector<Token>   components;
		std::vector<Token>   separators;
		std::vector<Token>   namespaces;

		[[nodiscard]] TokenSpan getSpan () const {
			const TokenSpan ts_first = root ? root->getSpan() : components.at(0).getSpan();
			return TokenSpan::spanThrough(ts_first, (namespaces.empty() ? components.back() : namespaces.back()).getSpan());
		}

		[[nodiscard]] std::string getSpelling () const {
			std::string s_spelling;
			for (std::size_t st_index = 0; st_index < components.size(); ++st_index) {
				if (st_index != 0) {
					s_spelling += separators[st_index - 1].getLexeme();
				}
				s_spelling += components[st_index].getLexeme();
			}
			for (const Token &name : namespaces) {
				s_spelling += toString(OColonColon);
				s_spelling += name.getLexeme();
			}
			return s_spelling;
		}
	};

	struct ImportSelection {
		struct Names {
			std::vector<Token> names;
			std::vector<Token> commas;

			[[nodiscard]] TokenSpan getSpan () const {
				const TokenSpan ts_first = names.at(0).getSpan();
				return TokenSpan::spanThrough(ts_first, names.back().getSpan());
			}
		};

		struct Wildcard {
			Token star;

			[[nodiscard]] TokenSpan getSpan () const {
				return star.getSpan();
			}
		};

		Token                         colon;
		std::variant<Names, Wildcard> value;

		[[nodiscard]] TokenSpan getSpan () const {
			return std::visit([]<typename Selection>(const Selection &selection) -> TokenSpan { return selection.getSpan(); }, value);
		}
	};

	enum class ImportKind { Module, StandardComponent, NamespaceOpening };

	struct ImportDeclaration {
		std::optional<Token>           visibility;
		Token                          keyword;
		ImportPath                     path;
		std::optional<ImportSelection> selection;
		Token                          terminator;
		ImportKind                     kind = ImportKind::Module;

		[[nodiscard]] TokenSpan getSpan () const {
			return TokenSpan::spanThrough(visibility ? visibility->getSpan() : keyword.getSpan(), selection ? selection->getSpan() : path.getSpan());
		}
	};

}
