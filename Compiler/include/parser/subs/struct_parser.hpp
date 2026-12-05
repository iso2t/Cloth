// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <token/token.hpp>

namespace cloth {

		class Parser;

		class StructParser {
		public:
				explicit StructParser (Parser &parser) : p_parser(parser) {
				}

				StructDeclaration        parse (const Token &keyword, std::optional<Token> visibility) const;
				IntrinsicTypeDeclaration parseIntrinsic (const Token &keyword, std::optional<Token> visibility, IntrinsicBinding binding) const;

		private:
				Parser &p_parser;

				std::optional<Token> parseMemberVisibility () const;
				void parseFields (std::vector<StructFieldDeclaration> &fields, std::optional<Token> visibility, const PublicBlockOrigin &publicBlock) const;
				MethodDeclaration parseMethod (std::optional<Token> visibility, bool allowIntrinsic) const;
		};

}
