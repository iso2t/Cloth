// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <format>
#include <span>

#include <ast/decl/declarations.hpp>
#include <ast/expr/expression.hpp>
#include <ast/type/type_parameters.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checker.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	bool Analyzer::consoleOverload (const Symbol &symbol) const {
		const auto &name       = symbol.name.getNameKey();
		const bool  printValue = name == "print" || name == "eprint";
		if (symbol.kind != SymbolKind::Function || symbol.visibility != Visibility::Public ||
		    (!printValue && name != "println" && name != "eprintln" && name != "input"))
			return false;
		const auto &decl  = declarations.at(&symbol);
		const auto  paths = m_libraryPaths.find(decl.file);
		if (decl.owner || paths == m_libraryPaths.end() || !paths->second.contains(CONSOLE_MODULE) || !inStandardNamespace(decl)) return false;
		if (name == "input") {
			if (decl.returns.size() != 1 || !decl.returns.front().nullable() || decl.returns.front().element() != ResolvedType(KString)) return false;
		} else if (!decl.returns.empty())
			return false;
		std::span<const ResolvedType> values = decl.parameters;
		if ((name == "print" || name == "println") && !values.empty()) {
			if (const auto &stream = values.back(); stream.name == "ConsoleStream" && stream.enumeration() &&
			                                        declarations.at(stream.declaration).enclosingNamespace == decl.enclosingNamespace &&
			                                        !callable(symbol)->parameters.back().isOptional())
				values = values.first(values.size() - 1);
		}
		const auto *typeParams = typeParameters(symbol);
		if (values.empty()) return !typeParams && !printValue;
		if (values.size() != 1 || callable(symbol)->parameters.front().isOptional()) return false;
		const auto &parameter = values.front();
		if (!typeParams)
			return name != "input" && callable(symbol)->parameters.front().type.ellipsis() && parameter.array() &&
			       parameter.element() == ResolvedType(KString);
		return typeParams->parameters.size() == 1 && parameter.nullable() && parameter.suffixes.size() == 1 &&
		       parameter.parameter == &typeParams->parameters.front();
	}

	void BodyChecker::checkConsoleText (const Token &name, const Expression &argument, const ResolvedType &type) {
		// Record the access at the caller for lifetime and default-argument diagnostics.
		if (!bindText(argument, type))
			fail(Code::InvalidBuiltinArgument, argument.getSpan(), std::format("'{}' requires a printable value, got {}", name.getLexeme(), type.spelling()));
	}

}
