// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/source/Visibility.rst

#include <format>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ast/decl/import_declaration.hpp>
#include <diagnostics.hpp>
#include <parser/parser.hpp>
#include <parser/subs/import_parser.hpp>
#include <token/token.hpp>

namespace cloth {

	ImportDeclaration ImportParser::parse () const {
		auto               visibility = p_parser.parseVisibility();
		const Token        t_keyword = p_parser.advance();
		const bool opensNamespace = !visibility && p_parser.peek().getLexeme() == toString(KNamespace) && p_parser.peek(1).getType() == TokenType::Identifier;
		if (opensNamespace) p_parser.advance();
		ImportKind kind = opensNamespace ? ImportKind::NamespaceOpening : ImportKind::Module;
		ImportPath path;
		if (!at(OColonColon)) {
			path.components.push_back(p_parser.expect(TokenType::Identifier, "an import path identifier"));
			if (!opensNamespace && path.components.front().getNameKey() == "std" && at(OColonColon)) kind = ImportKind::StandardComponent;
			while (!opensNamespace && at(kind == ImportKind::StandardComponent ? OColonColon : ODot)) {
				path.separators.push_back(p_parser.advance());
				path.components.push_back(p_parser.expect(TokenType::Identifier, "an import path identifier"));
			}
		} else {
			path.root = p_parser.peek();
		}
		while (at(OColonColon)) {
			p_parser.advance();
			path.namespaces.push_back(p_parser.expect(TokenType::Identifier, "a namespace name after '::'"));
		}
		std::optional<ImportSelection> selection;
		if (!opensNamespace && (visibility || !path.namespaces.empty() || at(OColon))) {
			const Token colon = p_parser.expect(OColon);
			selection         = at(OMul) ? ImportSelection{ colon, ImportSelection::Wildcard{ p_parser.advance() } } : ImportSelection{ colon, names() };
		}

		return { .visibility = std::move(visibility),
			     .keyword    = t_keyword,
			     .path       = std::move(path),
			     .selection  = std::move(selection),
			     .terminator = p_parser.requireSemicolon(opensNamespace ? "using namespace" : "import"),
			     .kind       = kind };
	}

	ImportSelection::Names ImportParser::names () const {
		using SeenNames = std::unordered_map<std::string, Token>;
		std::vector<Token> v_names;
		std::vector<Token> v_commas;
		SeenNames          m_seen;
		while (true) {
			const std::string s_description = v_names.empty() ? std::format("an imported declaration name or '{}' as the entire selection", toString(OMul)) :
			                                                    std::format("an imported declaration name after '{}'", toString(OComma));
			const Token       t_name        = p_parser.expect(TokenType::Identifier, s_description);
			if (const auto [fst, snd] = m_seen.try_emplace(t_name.getNameKey(), t_name); !snd) {
				throw cde::ImportErrors::duplicateSelection(fst->second, t_name);
			}
			v_names.push_back(t_name);
			if (!at(OComma)) {
				break;
			}
			v_commas.push_back(p_parser.advance());
		}
		return { .names = std::move(v_names), .commas = std::move(v_commas) };
	}

	bool ImportParser::at (const Operator op) const {
		const Token t_next = p_parser.peek();
		return t_next.getType() == TokenType::Operator && t_next.getLexeme() == toString(op);
	}

}
