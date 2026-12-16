// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cloth/format_spec.h>
#include <format>
#include <optional>
#include <string_view>
#include <vector>

#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/type/type_parameters.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checker.hpp>
#include <semantic/overload_resolution.hpp>

namespace cloth::semantic {
	const Symbol *Analyzer::formatRenderer (const Symbol &symbol) const {
		if (symbol.kind != SymbolKind::Function || symbol.name.getNameKey() != "format" || symbol.visibility != Visibility::Public) return nullptr;
		const auto &sig    = declarations.at(&symbol);
		const auto  paths  = m_libraryPaths.find(sig.file);
		const auto *params = typeParameters(symbol);
		if (sig.owner || !inStandardNamespace(sig) || paths == m_libraryPaths.end() || !paths->second.contains("std/format.co") || !params ||
		    params->parameters.size() != 1 || sig.parameters.size() != 2 || sig.parameters[0] != ResolvedType(KString) ||
		    !callable(symbol)->parameters[1].type.ellipsis() || sig.parameters[1].suffixes.size() != 1 ||
		    sig.parameters[1].element().parameter != &params->parameters[0] || sig.returns != ResultTypes{ ResolvedType(KString) })
			return nullptr;
		for (const auto *helper : lookup(symbol, "formatValue", SymbolKind::Function, false)) {
			const auto &render = declarations.at(helper);
			const auto *types  = typeParameters(*helper);
			if (render.file == sig.file && types && types->parameters.size() == 1 && render.returns == sig.returns && render.parameters.size() == 3 &&
			    render.parameters[0] == ResolvedType(KString) && render.parameters[1] == ResolvedType(KUsize) &&
			    render.parameters[2].parameter == &types->parameters[0] && render.parameters[2].suffixes.empty())
				return helper;
		}
		return nullptr;
	}

	namespace {
		struct Field {
			std::string_view spelling;
			char             conversion;
		};

		std::vector<Field> formatFields (std::string_view pattern, const TokenSpan &span) {
			std::vector<Field> fields;
			for (size_t at = 0; (at = pattern.find('%', at)) != pattern.npos;) {
				const size_t    start = at++;
				ClothFormatSpec spec;
				if (const char *error = clothReadFormatSpec(pattern.data(), pattern.size(), &at, &spec))
					fail(Code::InvalidFormat, span, std::format("format at byte {}: {}", start, error));
				if (spec.conversion != '%') fields.push_back({ pattern.substr(start, at - start), spec.conversion });
			}
			return fields;
		}
	}

	std::optional<std::string> BodyChecker::constantText (const Expression &source, const ExpressionFacts &facts) const {
		if (const auto *literal = dynamic_cast<const StringLiteral *>(&source)) return literal->value;
		const auto found = facts.find(&source);
		if (found == facts.end()) return {};
		const auto &info = found->second;
		if (info.knownText) return *info.knownText;
		if (const auto *cast = dynamic_cast<const CastExpression *>(&source); cast && !info.symbol) {
			const auto operand = facts.find(cast->operand.get());
			if (operand != facts.end() && info.types == operand->second.types) return constantText(*cast->operand, facts);
		}
		if (const auto *access = dynamic_cast<const ProviderAccessExpression *>(&source);
		    access && !info.symbol && access->name.getNameKey() == provider::S_NAME) {
			const auto receiver = facts.find(access->receiver.get());
			if (receiver != facts.end()) return constantEnumName(receiver->second);
		}
		if (info.symbol && info.symbol->kind == SymbolKind::Constant && isDeclarationName(source)) {
			if (const auto *text = std::get_if<std::string>(&analyzer.constantValue(*info.symbol, info.symbol->name))) return *text;
		}
		if (const auto *bound = storageBinding(info.binding); bound && bound->constantText && dynamic_cast<const NameExpression *>(&source))
			return *bound->constantText;
		const auto *sum = dynamic_cast<const BinaryExpression *>(&source);
		if (!sum || sum->op.getOperator() != OPlus || info.symbol || info.leftContext || info.rightContext) return {};
		auto left = constantText(*sum->left, facts);
		if (!left) return {};
		if (auto right = constantText(*sum->right, facts)) return std::move(*left) + *right;
		return {};
	}

	std::optional<ExpressionInfo> BodyChecker::checkFormatCall (const CallExpression &call, const Candidate &function, const Symbol &renderer) {
		const auto &written = call.suppliedArguments;
		if (written.empty()) return {};
		std::optional<ResolvedType> elementType;
		bool                        collectOne = false;
		if (call.typeArguments) {
			const std::vector<Candidate> candidates{ function };
			const auto                   match = selectCall(call.name, call.getSpan(), written, candidates, &*call.typeArguments, nullptr, nullptr).match;
			elementType                        = match.substitutions.at(&typeParameters(*function.symbol)->parameters.front());
			// A single array can itself be the value collected into the variadic parameter.
			collectOne = written.size() == 2 && match.placement.collection.has_value();
		}
		const auto labelIs      = [] (const CallArgument &arg, std::string_view name) { return arg.label && arg.label->getNameKey() == name; };
		const auto namedPattern = std::ranges::find_if(written, [&] (const auto &arg) { return labelIs(arg, "pattern"); });
		size_t     patternSlot  = namedPattern == written.end() ? 0 : static_cast<size_t>(namedPattern - written.begin());
		if (written[patternSlot].label && !labelIs(written[patternSlot], "pattern")) return {};
		auto   arguments    = std::make_shared<std::vector<CallArgument>>();
		size_t patternIndex = 0;
		bool   canSpread    = false;
		for (size_t i = 0; i < written.size(); ++i) {
			if (i == patternSlot) {
				patternIndex = arguments->size();
			} else {
				if (written[i].label && (!labelIs(written[i], "values") || written.size() != 2)) return {};
				if (written.size() == 2 && !collectOne) {
					if (const auto *list = dynamic_cast<const ArrayLiteral *>(written[i].expression.get())) {
						for (const auto &item : list->elements) arguments->push_back({ .expression = item });
						continue;
					}
					canSpread = true;
				}
			}
			arguments->push_back(written[i]);
		}
		auto operandContext = elementType;
		if (canSpread && operandContext) operandContext->suffixes.emplace_back(ArraySuffix{});
		const ResolvedType                       text(KString);
		const auto                              &pattern = *written[patternSlot].expression;
		std::optional<std::string>               constant;
		ExpressionFacts                          facts;
		auto                                     probe = makeProbe(&facts);
		std::vector<std::optional<ResolvedType>> types;
		bool                                     reachable = true;
		std::optional<BodyChecker>               skipped;
		for (size_t i = 0; i < arguments->size(); ++i) {
			const auto &source = *arguments->at(i).expression;
			auto       &path   = probe.onPath(reachable, skipped);
			if (i == patternIndex) {
				const auto info = path.checkArgument(source, text, true, false);
				constant        = path.constantText(source, facts);
				reachable &= info.fallsThrough;
			} else {
				types.push_back(path.scalar(source, operandContext ? &*operandContext : nullptr));
				reachable &= types.back().has_value();
			}
		}
		const bool spread = canSpread && types.front() && types.front()->array();
		if (canSpread && !spread && written[1 - patternSlot].label) return {};
		const auto fields = constant ? formatFields(*constant, pattern.getSpan()) : std::vector<Field>{};
		// Specialization decides whether a bare type parameter supplies one scalar or a whole array.
		const bool inferElement = !call.typeArguments || (!call.typeArguments->arguments.empty() && call.typeArguments->arguments.front().isPlaceholder());
		if (inferElement && (canSpread || collectOne) && types.front() && types.front()->parameter && types.front()->suffixes.empty()) return {};
		if (constant) {
			const std::optional<uint64_t> count = spread ? types.front()->arrayExtent() : std::optional<uint64_t>(types.size());
			if (count && *count != fields.size())
				fail(Code::InvalidFormat, pattern.getSpan(),
				     std::format("format requires {} argument{}, received {}", fields.size(), fields.size() == 1 ? "" : "s", *count));
		}
		const size_t checked = constant ? fields.size() : pd_default ? types.size() : 0;
		for (size_t i = 0; i < checked; ++i) {
			const size_t arg = spread ? 0 : i;
			if (!types[arg]) continue;
			const auto  type       = elementType.value_or(spread ? types[arg]->element() : *types[arg]);
			const auto &source     = *arguments->at(arg < patternIndex ? arg : arg + 1).expression;
			const char  conversion = constant ? fields[i].conversion : 's';
			const auto  provider   = conversion == 's' ? textConversion(type) : std::nullopt;
			if (pd_default && provider && provider->callsFormatter) formatterMayRun(source, type, provider->formatter.has_value());
			if (!constant || type.dependent()) continue;
			const bool fits = conversion == 's'              ? provider.has_value() :
			                  conversion == 'c'              ? type == ResolvedType(KCharacter) :
			                  conversion == 'u'              ? type.unsignedInteger() :
			                  clothFormatInteger(conversion) ? type.integer() :
			                                                   type.floating();
			if (!fits)
				fail(Code::InvalidFormat, source.getSpan(), std::format("format argument {} for {} has type {}", i + 1, fields[i].spelling, type.spelling()));
		}
		// Homogeneous calls use the source function and the ordinary variadic/array ABI.
		const bool homogeneous = types.empty() || (types.front() && *types.front() != ResolvedType(KNull) &&
		                                           std::ranges::all_of(types, [&] (const auto &type) { return type == types.front(); }));
		if (spread || call.typeArguments || homogeneous) return {};

		auto pack                            = std::make_shared<FormatCall>();
		pack->renderer                       = &renderer;
		pack->patternIndex                   = patternIndex;
		bool                       continues = true;
		std::optional<BodyChecker> unreachable;
		for (size_t i = 0; i < arguments->size(); ++i) {
			auto       &path    = onPath(continues, unreachable);
			const auto &operand = *arguments->at(i).expression;
			if (i == patternIndex) {
				continues &= path.checkArgument(operand, text, true, false).fallsThrough;
				continue;
			}
			auto type = path.scalar(operand);
			continues &= type.has_value();
			if (type && record && continues) {
				if (*type == ResolvedType(KNull)) {
					*type = text;
					type->suffixes.emplace_back(NullableSuffix{});
				}
				const Substitutions substitutions{ { &typeParameters(renderer)->parameters.front(), *type } };
				pack->instances.push_back(analyzer.useCallable(renderer, substitutions, context, operand.getSpan()));
			}
		}
		if (continues) invalidateShared();
		return ExpressionInfo{ .types = { text }, .groupedArguments = std::move(arguments), .formatCall = std::move(pack), .fallsThrough = continues };
	}
}
