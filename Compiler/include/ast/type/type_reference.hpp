// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <token/token.hpp>

namespace cloth {

	class TypeReference;

	struct TypeArgumentList {
		Token                      opening;
		std::vector<TypeReference> arguments;
		Token                      closing;

		[[nodiscard]] TokenSpan getSpan () const {
			return TokenSpan::spanThrough(opening.getSpan(), closing.getSpan());
		}

		[[nodiscard]] bool hasPlaceholders () const;
	};

	struct PointerLayer {
		bool                     readOnlyTarget = false;
		std::optional<TokenSpan> nullable       = {};
	};

	struct ParsedArrayExtent {
		Token                value;
		std::vector<Token>   qualifiers = {};
		std::optional<Token> owner      = {};

		[[nodiscard]] const Token &root () const {
			if (!qualifiers.empty()) return qualifiers.front();
			return owner ? *owner : value;
		}

		[[nodiscard]] TokenSpan getSpan () const {
			return TokenSpan::spanThrough(root().getSpan(), value.getSpan());
		}

		[[nodiscard]] std::string rootNameKey () const {
			const auto &key = root().getNameKey();
			return key.substr(0, key.find(toString(ODot)));
		}

		[[nodiscard]] std::string getSpelling () const;
	};

	// One written bracket pair and the optional '?' immediately following it.
	struct ParsedArraySuffix {
		TokenSpan                        brackets;
		std::optional<ParsedArrayExtent> extent;
		std::optional<TokenSpan>         nullable;
	};

	class TypeReference {
	public:
		explicit TypeReference (const Token &name, bool isUnsigned = false, std::optional<Token> width = std::nullopt,
		                        const std::optional<TokenSpan> &span = std::nullopt, std::vector<ParsedArraySuffix> arraySuffixes = {},
		                        std::optional<TokenSpan> nullable = std::nullopt, std::optional<TypeArgumentList> application = std::nullopt);

		[[nodiscard]] const Token &getName () const {
			return t_name;
		}

		[[nodiscard]] const std::vector<Token> &qualifiers () const {
			return v_qualifiers;
		}

		void qualifyWith (std::vector<Token> qualifiers) {
			if (!qualifiers.empty()) t_span = TokenSpan::spanThrough(qualifiers.front().getSpan(), t_span);
			v_qualifiers = std::move(qualifiers);
		}

		[[nodiscard]] bool isUnsigned () const {
			return b_unsigned;
		}

		[[nodiscard]] const std::optional<Token> &getWidth () const {
			return opt_width;
		}

		[[nodiscard]] TokenSpan getSpan () const {
			return t_span;
		}

		[[nodiscard]] const std::vector<ParsedArraySuffix> &getArraySuffixes () const {
			return v_arraySuffixes;
		}

		[[nodiscard]] const std::optional<TokenSpan> &getNullable () const {
			return opt_nullable;
		}

		[[nodiscard]] const std::optional<TypeArgumentList> &getApplication () const {
			return opt_application;
		}

		[[nodiscard]] bool                              hasNullability () const;
		[[nodiscard]] bool                              isPlaceholder () const;
		[[nodiscard]] bool                              capturesWidth () const;
		[[nodiscard]] const std::vector<TypeReference> &getTypeArguments () const;
		[[nodiscard]] const Token                      *getBareIdentifier () const;
		[[nodiscard]] std::string                       getSpelling () const;

		[[nodiscard]] const std::vector<PointerLayer> &getPointerLayers () const {
			return v_pointerLayers;
		}

		[[nodiscard]] std::size_t getPointerDepth () const {
			return v_pointerLayers.size();
		}

		[[nodiscard]] bool isReference () const {
			return b_reference;
		}

		void finishStorageType (std::vector<PointerLayer> pointers, bool byReference, const TokenSpan &span);

		void finishVariadicParameter (const TokenSpan &ellipsis) {
			opt_ellipsis = ellipsis;
			t_span       = TokenSpan::spanThrough(t_span, ellipsis);
		}

		[[nodiscard]] const std::optional<TokenSpan> &ellipsis () const {
			return opt_ellipsis;
		}

	private:
		Token                           t_name;
		std::vector<Token>              v_qualifiers;
		bool                            b_unsigned;
		std::optional<Token>            opt_width;
		TokenSpan                       t_span;
		std::vector<ParsedArraySuffix>  v_arraySuffixes;
		std::optional<TokenSpan>        opt_nullable;
		std::optional<TypeArgumentList> opt_application;
		std::vector<PointerLayer>       v_pointerLayers;
		bool                            b_reference = false;
		std::optional<TokenSpan>        opt_ellipsis;
	};

}
