// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ast/type/type_reference.hpp>
#include <token/token.hpp>

namespace cloth {

	bool TypeArgumentList::hasPlaceholders () const {
		return std::ranges::any_of(arguments, [] (const TypeReference &argument) { return argument.isPlaceholder(); });
	}

	std::string ParsedArrayExtent::getSpelling () const {
		std::string spelling;
		for (const Token &qualifier : qualifiers) {
			spelling += qualifier.getLexeme();
			spelling += toString(OColonColon);
		}
		if (owner) {
			spelling += owner->getLexeme();
			spelling += toString(ODot);
		}
		return spelling + value.getLexeme();
	}

	TypeReference::TypeReference (const Token &name, bool isUnsigned, std::optional<Token> width, const std::optional<TokenSpan> &span,
	                              std::vector<ParsedArraySuffix> arraySuffixes, std::optional<TokenSpan> nullable,
	                              std::optional<TypeArgumentList> application) :
	    t_name(name),
	    b_unsigned(isUnsigned),
	    opt_width(std::move(width)),
	    t_span(span.value_or(name.getSpan())),
	    v_arraySuffixes(std::move(arraySuffixes)),
	    opt_nullable(std::move(nullable)),
	    opt_application(std::move(application)) {
	}

	bool TypeReference::hasNullability () const {
		return opt_nullable || std::ranges::any_of(v_arraySuffixes, &std::optional<TokenSpan>::has_value, &ParsedArraySuffix::nullable) ||
		       std::ranges::any_of(v_pointerLayers, &std::optional<TokenSpan>::has_value, &PointerLayer::nullable);
	}

	void TypeReference::finishStorageType (std::vector<PointerLayer> pointers, bool byReference, const TokenSpan &span) {
		v_pointerLayers = std::move(pointers);
		b_reference     = byReference;
		t_span          = span;
	}

	bool TypeReference::isPlaceholder () const {
		return t_name.getType() == TokenType::Operator && t_name.getLexeme() == toString(OUnderscore);
	}

	bool TypeReference::capturesWidth () const {
		return opt_width && opt_width->getLexeme() == toString(KAuto);
	}

	const std::vector<TypeReference> &TypeReference::getTypeArguments () const {
		static constexpr std::vector<TypeReference> v_empty;
		return opt_application ? opt_application->arguments : v_empty;
	}

	const Token *TypeReference::getBareIdentifier () const {
		if (v_qualifiers.empty() && t_name.getType() == TokenType::Identifier && t_name.getLexeme().find(toString(ODot)) == std::string::npos && !b_unsigned &&
		    !opt_width && v_arraySuffixes.empty() && !hasNullability() && !opt_application && v_pointerLayers.empty() && !b_reference && !opt_ellipsis) {
			return &t_name;
		}
		return nullptr;
	}

	std::string TypeReference::getSpelling () const {
		std::string s_spelling;
		if (!v_pointerLayers.empty() && v_pointerLayers.front().readOnlyTarget) {
			s_spelling += toString(KConst);
			s_spelling += ' ';
		}
		if (b_unsigned) {
			s_spelling += toString(KUnsigned);
			s_spelling += ' ';
		}
		for (const Token &qualifier : v_qualifiers) {
			s_spelling += qualifier.getLexeme();
			s_spelling += toString(OColonColon);
		}
		s_spelling += t_name.getLexeme();

		if (opt_width) {
			s_spelling += toString(OLess);
			s_spelling += opt_width->getLexeme();
			s_spelling += toString(OGreater);
		}

		if (opt_application) {
			s_spelling += toString(OLess);
			const std::vector<TypeReference> &v_arguments = opt_application->arguments;
			for (std::size_t st_index = 0; st_index < v_arguments.size(); ++st_index) {
				if (st_index != 0) {
					s_spelling += toString(OComma);
					s_spelling += ' ';
				}
				s_spelling += v_arguments[st_index].getSpelling();
			}
			s_spelling += toString(OGreater);
		}

		if (opt_nullable) {
			s_spelling += toString(OQuestion);
		}

		for (const ParsedArraySuffix &suffix : v_arraySuffixes) {
			s_spelling += toString(OBracketOpen);
			if (suffix.extent) s_spelling += suffix.extent->getSpelling();
			s_spelling += toString(OBracketClose);
			if (suffix.nullable) s_spelling += toString(OQuestion);
		}

		for (const PointerLayer &layer : v_pointerLayers) {
			if (&layer != &v_pointerLayers.front() && layer.readOnlyTarget) {
				s_spelling += ' ';
				s_spelling += toString(KConst);
			}
			s_spelling += toString(OMul);
			if (layer.nullable) s_spelling += toString(OQuestion);
		}
		if (b_reference) s_spelling += toString(OAmpersand);
		if (opt_ellipsis) s_spelling += toString(OEllipsis);
		return s_spelling;
	}

}
