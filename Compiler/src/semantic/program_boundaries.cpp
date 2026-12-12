// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/type/type_parameters.hpp>
#include <diagnostics.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
	namespace {

		struct IntrinsicSite {
			std::string_view               path;
			std::string_view               owner;
			bool                           ownership = false;
			std::optional<PrimitiveFamily> family    = {};
		};

		constexpr IntrinsicSite UTF8{ .path = "std/strings.co", .owner = {} };
		constexpr IntrinsicSite CONSOLE{ .path = CONSOLE_MODULE, .owner = {} };
		constexpr IntrinsicSite SYSTEM{ .path = "std/system.co", .owner = {} };
		constexpr IntrinsicSite PATH_IO{ .path = "std/paths.co", .owner = {} };
		constexpr IntrinsicSite FILE_IO{ .path = "std/files.co", .owner = "File" };
		constexpr IntrinsicSite OWNERSHIP{ .path = COLLECTIONS_MODULE, .owner = "OwningList", .ownership = true };
		constexpr IntrinsicSite INTEGER{ .path = NUMERIC_MODULE, .owner = "Integer", .family = PrimitiveFamily::Integer };
		constexpr IntrinsicSite FLOAT{ .path = NUMERIC_MODULE, .owner = "Float", .family = PrimitiveFamily::Float };
		constexpr IntrinsicSite NUMERIC{ .path = NUMERIC_MODULE, .owner = {} };
		constexpr IntrinsicSite MATH{ .path = "std/math.co", .owner = {} };
		constexpr IntrinsicSite MEMORY{ .path = "std/memory.co", .owner = {} };
		constexpr IntrinsicSite CHARACTER{ .path = PRIMITIVE_MODULE, .owner = "Char", .family = PrimitiveFamily::Char };
		constexpr IntrinsicSite STRING{ .path = PRIMITIVE_MODULE, .owner = "String", .family = PrimitiveFamily::String };
		constexpr IntrinsicSite TEXT{ .path = PRIMITIVE_MODULE, .owner = {} };
		constexpr IntrinsicSite FORMAT{ .path = "std/format.co", .owner = {} };

		struct IntrinsicSpec {
			std::string_view     id;
			LibraryIntrinsic     operation;
			const IntrinsicSite &site;
		};

		constexpr IntrinsicSpec INTRINSICS[] = {
			{ .id = "format.parts", .operation = LibraryIntrinsic::FormatParts, .site = FORMAT },
			{ .id = "format.join", .operation = LibraryIntrinsic::FormatJoin, .site = FORMAT },
			{ .id = "format.scalar", .operation = LibraryIntrinsic::FormatScalar, .site = FORMAT },
			{ .id = "format.text", .operation = LibraryIntrinsic::FormatText, .site = FORMAT },
			{ .id = "memory.move", .operation = LibraryIntrinsic::MemoryMove, .site = MEMORY },
			{ .id = "memory.free", .operation = LibraryIntrinsic::MemoryFree, .site = MEMORY },
			{ .id = "console.write", .operation = LibraryIntrinsic::ConsoleWrite, .site = CONSOLE },
			{ .id = "console.write_error", .operation = LibraryIntrinsic::ConsoleWriteError, .site = CONSOLE },
			{ .id = "console.read_line", .operation = LibraryIntrinsic::ConsoleReadLine, .site = CONSOLE },
			{ .id = "system.exit", .operation = LibraryIntrinsic::SystemExit, .site = SYSTEM },
			{ .id = "system.exit_message", .operation = LibraryIntrinsic::SystemExitMessage, .site = SYSTEM },
			{ .id = "char.code_point", .operation = LibraryIntrinsic::CharCodePoint, .site = CHARACTER },
			{ .id = "char.format", .operation = LibraryIntrinsic::CharFormat, .site = CHARACTER },
			{ .id = "char.is_whitespace", .operation = LibraryIntrinsic::CharWhitespace, .site = CHARACTER },
			{ .id = "char.is_letter", .operation = LibraryIntrinsic::CharLetter, .site = CHARACTER },
			{ .id = "char.is_digit", .operation = LibraryIntrinsic::CharDigit, .site = CHARACTER },
			{ .id = "char.is_upper", .operation = LibraryIntrinsic::CharUpper, .site = CHARACTER },
			{ .id = "char.is_lower", .operation = LibraryIntrinsic::CharLower, .site = CHARACTER },
			{ .id = "char.map_case", .operation = LibraryIntrinsic::CharMapCase, .site = CHARACTER },
			{ .id = "string.find", .operation = LibraryIntrinsic::StringFind, .site = STRING },
			{ .id = "string.matches_affix", .operation = LibraryIntrinsic::StringMatchesAffix, .site = STRING },
			{ .id = "string.char_at", .operation = LibraryIntrinsic::StringCharAt, .site = STRING },
			{ .id = "string.substring", .operation = LibraryIntrinsic::StringSubstring, .site = STRING },
			{ .id = "string.to_chars", .operation = LibraryIntrinsic::StringToChars, .site = STRING },
			{ .id = "string.split", .operation = LibraryIntrinsic::StringSplit, .site = STRING },
			{ .id = "string.encode_chars", .operation = LibraryIntrinsic::StringEncodeChars, .site = TEXT },
			{ .id = "string.concat_parts", .operation = LibraryIntrinsic::StringConcatParts, .site = TEXT },
			{ .id = "integer.leading_zeros", .operation = LibraryIntrinsic::IntegerLeadingZeros, .site = INTEGER },
			{ .id = "integer.trailing_zeros", .operation = LibraryIntrinsic::IntegerTrailingZeros, .site = INTEGER },
			{ .id = "integer.to_string_radix", .operation = LibraryIntrinsic::IntegerToStringRadix, .site = INTEGER },
			{ .id = "float.abs", .operation = LibraryIntrinsic::FloatAbs, .site = FLOAT },
			{ .id = "float.format", .operation = LibraryIntrinsic::FloatFormat, .site = FLOAT },
			{ .id = "math.sin", .operation = LibraryIntrinsic::MathSin, .site = MATH },
			{ .id = "math.cos", .operation = LibraryIntrinsic::MathCos, .site = MATH },
			{ .id = "math.tan", .operation = LibraryIntrinsic::MathTan, .site = MATH },
			{ .id = "math.atan2", .operation = LibraryIntrinsic::MathAtan2, .site = MATH },
			{ .id = "numeric.error", .operation = LibraryIntrinsic::NumericError, .site = NUMERIC },
			{ .id = "numeric.ordered", .operation = LibraryIntrinsic::NumericOrdered, .site = NUMERIC },
			{ .id = "text.utf8.decode", .operation = LibraryIntrinsic::DecodeUtf8, .site = UTF8 },
			{ .id = "io.path.directory_status", .operation = LibraryIntrinsic::PathDirectoryStatus, .site = PATH_IO },
			{ .id = "io.path.read_directory", .operation = LibraryIntrinsic::PathReadDirectory, .site = PATH_IO },
			{ .id = "io.file.open", .operation = LibraryIntrinsic::FileOpen, .site = FILE_IO },
			{ .id = "io.file.open_write", .operation = LibraryIntrinsic::FileOpenWrite, .site = FILE_IO },
			{ .id = "io.file.read", .operation = LibraryIntrinsic::FileRead, .site = FILE_IO },
			{ .id = "io.file.write", .operation = LibraryIntrinsic::FileWrite, .site = FILE_IO },
			{ .id = "io.file.close", .operation = LibraryIntrinsic::FileClose, .site = FILE_IO },
			{ .id = "io.file.close_checked", .operation = LibraryIntrinsic::FileCloseChecked, .site = FILE_IO },
			{ .id = "io.file.seek", .operation = LibraryIntrinsic::FileSeek, .site = FILE_IO },
			{ .id = "collections.ownership.acquire", .operation = LibraryIntrinsic::OwnershipAcquire, .site = OWNERSHIP },
			{ .id = "collections.ownership.release", .operation = LibraryIntrinsic::OwnershipRelease, .site = OWNERSHIP },
			{ .id = "collections.ownership.delete", .operation = LibraryIntrinsic::OwnershipDelete, .site = OWNERSHIP },
			{ .id = "collections.ownership.check_mutation", .operation = LibraryIntrinsic::OwnershipCheckMutation, .site = OWNERSHIP },
			{ .id = "collections.ownership.set_cleanup", .operation = LibraryIntrinsic::OwnershipSetCleanup, .site = OWNERSHIP },
		};

		[[noreturn]] void invalidIntrinsic (const IntrinsicBinding &body, std::string reason) {
			throw cde::ClothDiagnostic(Code::InvalidIntrinsicBinding, std::format("Invalid compiler binding '{}': {}", body.getId(), reason),
			                           { { .span = body.operation.getSpan(), .text = "binding declared here" } });
		}

		const Symbol &fileError (const SymbolScope &scope, LibraryIntrinsic operation, const IntrinsicBody &body) {
			const auto it_enum = scope.find("FileError");
			if (it_enum != scope.end()) {
				for (const Symbol &sym : it_enum->second) {
					const TypeDeclaration *const *td_type   = std::get_if<const TypeDeclaration *>(&sym.declaration);
					const EnumDeclaration        *ed_errors = td_type ? dynamic_cast<const EnumDeclaration *>(*td_type) : nullptr;
					if (ed_errors && std::ranges::all_of(fileErrorCases(operation), [&] (std::string_view name) {
						    return std::ranges::any_of(ed_errors->cases, [&] (const EnumCaseDeclaration &entry) { return entry.name.getNameKey() == name; });
					    }))
						return sym;
				}
			}
			invalidIntrinsic(body, "requires the library FileError enum with its registered cases");
		}

		ResolvedType nullable (ResolvedType type) {
			type.suffixes.emplace_back(NullableSuffix{});
			return type;
		}

		ResolvedType bytes () {
			ResolvedType rt_bytes{ std::string(unsignedIntegerSpelling()) };
			rt_bytes.width = 8;
			rt_bytes.suffixes.emplace_back(ArraySuffix{});
			return rt_bytes;
		}

		ResolvedType arrayOf (Keyword element) {
			ResolvedType type(element);
			type.suffixes.emplace_back(ArraySuffix{});
			return type;
		}

		std::string typeList (const ResultTypes &types) {
			std::string s_types;
			for (const ResolvedType &rt_type : types) {
				if (!s_types.empty()) {
					s_types += toString(OComma);
					s_types += ' ';
				}
				s_types += rt_type.spelling();
			}
			return s_types;
		}

		[[noreturn]] void invalidMainReturn (const CallableSignature &main) {
			const TokenSpan ts_returns = TokenSpan::spanThrough(main.returnTypes.front().getSpan(), main.returnTypes.back().getSpan());
			throw cde::ClothDiagnostic(Code::InvalidMainReturn,
			                           std::format("Main must return {}, {}, or a signed {} at a supported width", toString(KVoid), toString(KIsize),
			                                       toString(KInteger)),
			                           { { .span = ts_returns, .text = "invalid entry-point return type" } });
		}

	}

	void Analyzer::registerIntrinsics () {
		// Symbol scopes are ordered by name. Report duplicate bindings in declaration order.
		struct IntrinsicDeclaration {
			const Symbol           *symbol;
			const IntrinsicBinding *body;
		};

		std::vector<IntrinsicDeclaration> v_bindings;
		for (const Symbol *sym : v_order) {
			if (const auto *type = asIntrinsicType(sym)) v_bindings.push_back({ .symbol = sym, .body = &type->binding });
			const CallableSignature *cs_signature = callable(*sym);
			const FunctionBody      *fb_body      = cs_signature ? cs_signature->executableBody() : nullptr;
			if (fb_body) {
				if (const IntrinsicBody *ib_body = std::get_if<IntrinsicBody>(&fb_body->value)) v_bindings.push_back({ .symbol = sym, .body = ib_body });
			}
		}
		std::ranges::sort(v_bindings, {}, [&] (const IntrinsicDeclaration &binding) {
			const TokenSpan ts_operation = binding.body->operation.getSpan();
			return std::tuple{ declarations.at(binding.symbol).file, ts_operation.startLine, ts_operation.startCol };
		});
		std::map<LibraryIntrinsic, const IntrinsicBinding *> m_registered;
		for (const IntrinsicDeclaration &binding : v_bindings) {
			const Symbol           &sym          = *binding.symbol;
			const IntrinsicBinding &ib_body      = *binding.body;
			DeclarationInfo        &di_signature = declarations.at(&sym);
			const auto              it_paths     = m_libraryPaths.find(di_signature.file);
			if (it_paths == m_libraryPaths.end()) invalidIntrinsic(ib_body, "requires a declaration imported from the selected standard library");
			if (const auto *type = asIntrinsicType(&sym)) {
				if (!type->self.primitiveSelf) invalidIntrinsic(ib_body, "unknown primitive family");
				const auto module = numericFamily(*type->self.primitiveSelf) ? NUMERIC_MODULE : PRIMITIVE_MODULE;
				if (!it_paths->second.contains(module) || di_signature.owner || !inStandardNamespace(di_signature) || sym.visibility != Visibility::Public)
					invalidIntrinsic(ib_body, "requires a public declaration in namespace std in " + std::string(module));
				if (!m_primitiveFamilies.emplace(*type->self.primitiveSelf, &sym).second)
					invalidIntrinsic(ib_body, std::format("the {} family already has a declaration", primitiveFamilyName(*type->self.primitiveSelf)));
				continue;
			}
			const IntrinsicSpec *is_spec = std::ranges::find(INTRINSICS, ib_body.getId(), &IntrinsicSpec::id);
			if (is_spec == std::end(INTRINSICS)) invalidIntrinsic(ib_body, "unknown operation");
			const IntrinsicSite    &is_site    = is_spec->site;
			const ClassDeclaration *cd_owner   = asClass(di_signature.owner);
			const bool              b_function = sym.kind == SymbolKind::Function && !di_signature.owner;
			const bool              b_method   = sym.kind == SymbolKind::Method && cd_owner && !declarations.at(di_signature.owner).owner &&
			                                     cd_owner->name.getNameKey() == is_site.owner;
			if (is_site.family) {
				const auto *owner     = asIntrinsicType(di_signature.owner);
				const bool  formatter = is_spec->operation == LibraryIntrinsic::FloatFormat || is_spec->operation == LibraryIntrinsic::CharFormat;
				const bool  member    = formatter ? sym.kind == SymbolKind::Operator && sym.name.getNameKey() == provider::S_STRING :
				                                    sym.kind == SymbolKind::Method;
				if (!member || !owner || owner->self.primitiveSelf != is_site.family || !it_paths->second.contains(is_site.path))
					invalidIntrinsic(ib_body, std::format("requires {} on the {} primitive family in {}", formatter ? "operator ::str" : "a method",
					                                      is_site.owner, is_site.path));
			} else if (!(is_site.owner.empty() ? b_function : b_method) || !it_paths->second.contains(is_site.path) || !inStandardNamespace(di_signature))
				invalidIntrinsic(ib_body, std::format("requires the registered declaration in {}{} within namespace std", is_site.path,
				                                      is_site.owner.empty() ? std::string{} : std::format(" on class '{}'", is_site.owner)));
			const CallableSignature &cs_signature = *callable(sym);
			const auto              *md_method    = dynamic_cast<const MethodDeclaration *>(&cs_signature);
			if (is_site.ownership && (sym.visibility != Visibility::Private || typeParameters(sym)))
				invalidIntrinsic(ib_body, "requires a private method with no method type parameters");
			const bool optional = std::ranges::any_of(cs_signature.parameters, &ParameterDeclaration::isOptional);
			if (is_site.family && (optional || typeParameters(sym)))
				invalidIntrinsic(ib_body, "requires a primitive member with required parameters and no method type parameters");
			if ((cd_owner && (!cd_owner->finalKeyword || (cd_owner->typeParameters && !is_site.ownership))) ||
			    (md_method && (md_method->virtualPrefix || md_method->overridePrefix)) ||
			    (!cd_owner && typeParameters(sym) && !consumesHeapOwner(is_spec->operation) && is_spec->operation != LibraryIntrinsic::FormatScalar) ||
			    optional)
				invalidIntrinsic(ib_body,
				                 std::format("requires a concrete function or ordinary method on a {} class with required parameters", toString(KFinal)));
			const IntrinsicBinding *&ib_first = m_registered[is_spec->operation];
			if (ib_first)
				throw cde::ClothDiagnostic(Code::InvalidIntrinsicBinding, std::format("Compiler binding '{}' is already declared", ib_body.getId()),
				                           { { .span = ib_body.operation.getSpan(), .text = "duplicate binding" },
				                             { .span = ib_first->operation.getSpan(), .text = "first declared here" } });
			ib_first               = &ib_body;
			di_signature.intrinsic = is_spec->operation;
			if (is_spec->operation == LibraryIntrinsic::OwnershipSetCleanup) sym_owningList = di_signature.owner;
		}
	}

	void Analyzer::checkIntrinsicSignature (const Symbol &symbol, LibraryIntrinsic operation) const {
		const DeclarationInfo &di_signature = declarations.at(&symbol);
		const auto            &ib_body      = std::get<IntrinsicBody>(callable(symbol)->executableBody()->value);
		ResultTypes            v_parameters, v_results;
		switch (operation) {
			case LibraryIntrinsic::FormatParts:
				v_parameters = { ResolvedType(KString), ResolvedType(KUsize) };
				v_results    = { arrayOf(KString) };
				break;
			case LibraryIntrinsic::FormatText:
				v_parameters = { ResolvedType(KString), ResolvedType(KString) };
				v_results    = { ResolvedType(KString) };
				break;
			case LibraryIntrinsic::FormatScalar: {
				const auto *params = typeParameters(symbol);
				if (!params || params->parameters.size() != 1 || di_signature.parameters.size() != 3 ||
				    di_signature.parameters[2].parameter != &params->parameters.front() || !di_signature.parameters[2].suffixes.empty())
					invalidIntrinsic(ib_body, "requires (string, usize, T) -> string");
				v_parameters = { ResolvedType(KString), ResolvedType(KUsize), di_signature.parameters[2] };
				v_results    = { ResolvedType(KString) };
				break;
			}
			case LibraryIntrinsic::MemoryMove:
			case LibraryIntrinsic::MemoryFree: {
				const auto *parameters = typeParameters(symbol);
				const bool  move       = operation == LibraryIntrinsic::MemoryMove;
				if (symbol.visibility != Visibility::Public || !parameters || parameters->parameters.size() != 1 ||
				    !parameters->parameters.front().bounds.empty() || parameters->parameters.front().defaultType || di_signature.parameters.size() != 1 ||
				    di_signature.parameters.front().parameter != &parameters->parameters.front() || !di_signature.parameters.front().suffixes.empty() ||
				    (move ? di_signature.returns != di_signature.parameters : !di_signature.returns.empty()))
					invalidIntrinsic(ib_body, std::format("requires a public function with one unconstrained type parameter T and signature (T) -> {}",
					                                      move ? "T" : toString(KVoid)));
				return;
			}
			case LibraryIntrinsic::CharCodePoint:
				v_results = { ResolvedType(KInteger) };
				break;
			case LibraryIntrinsic::CharWhitespace:
			case LibraryIntrinsic::CharLetter:
			case LibraryIntrinsic::CharDigit:
			case LibraryIntrinsic::CharUpper:
			case LibraryIntrinsic::CharLower:
				v_results = { ResolvedType(KBoolean) };
				break;
			case LibraryIntrinsic::CharMapCase:
				v_parameters = { ResolvedType(KBoolean) };
				v_results    = { ResolvedType(KCharacter) };
				break;
			case LibraryIntrinsic::StringFind:
				v_parameters = { ResolvedType(KString), ResolvedType(KBoolean) };
				v_results    = { nullable(ResolvedType(KUsize)) };
				break;
			case LibraryIntrinsic::StringMatchesAffix:
				v_parameters = { ResolvedType(KString), ResolvedType(KBoolean) };
				v_results    = { ResolvedType(KBoolean) };
				break;
			case LibraryIntrinsic::StringCharAt:
				v_parameters = { ResolvedType(KUsize) };
				v_results    = { ResolvedType(KCharacter) };
				break;
			case LibraryIntrinsic::StringSubstring:
				v_parameters = { ResolvedType(KUsize), ResolvedType(KUsize) };
				v_results    = { ResolvedType(KString) };
				break;
			case LibraryIntrinsic::StringToChars:
				v_results = { arrayOf(KCharacter) };
				break;
			case LibraryIntrinsic::StringSplit:
				v_parameters = { ResolvedType(KString) };
				v_results    = { arrayOf(KString) };
				break;
			case LibraryIntrinsic::StringEncodeChars:
				v_parameters = { arrayOf(KCharacter) };
				v_results    = { ResolvedType(KString) };
				break;
			case LibraryIntrinsic::StringConcatParts:
			case LibraryIntrinsic::FormatJoin:
				v_parameters = { arrayOf(KString) };
				v_results    = { ResolvedType(KString) };
				break;
			case LibraryIntrinsic::IntegerLeadingZeros:
			case LibraryIntrinsic::IntegerTrailingZeros:
				v_results = { ResolvedType(KUsize) };
				break;
			case LibraryIntrinsic::IntegerToStringRadix:
				v_parameters = { ResolvedType(KInteger) };
				[[fallthrough]];
			case LibraryIntrinsic::FloatFormat:
			case LibraryIntrinsic::CharFormat:
				v_results = { ResolvedType(KString) };
				break;
			case LibraryIntrinsic::FloatAbs:
				v_results = { ownerType(*di_signature.owner) };
				break;
			case LibraryIntrinsic::MathSin:
			case LibraryIntrinsic::MathCos:
			case LibraryIntrinsic::MathTan:
			case LibraryIntrinsic::MathAtan2: {
				ResolvedType f64(KFloat);
				f64.width = 64;
				v_parameters.assign(operation == LibraryIntrinsic::MathAtan2 ? 2 : 1, f64);
				v_results = { f64 };
				break;
			}
			case LibraryIntrinsic::NumericOrdered:
				if (!program.numberInterface) invalidIntrinsic(ib_body, "requires the standard Number interface");
				v_parameters = { ownerType(*program.numberInterface), ownerType(*program.numberInterface), ResolvedType(KBoolean) };
				v_results    = { ResolvedType(KBoolean) };
				break;
			case LibraryIntrinsic::ConsoleWrite:
			case LibraryIntrinsic::ConsoleWriteError:
			case LibraryIntrinsic::NumericError:
				v_parameters = { ResolvedType(KString) };
				break;
			case LibraryIntrinsic::ConsoleReadLine:
				v_parameters = { ResolvedType(KString) };
				v_results    = { nullable(ResolvedType(KString)) };
				break;
			case LibraryIntrinsic::SystemExit:
				v_parameters = { ResolvedType(KIsize) };
				break;
			case LibraryIntrinsic::SystemExitMessage:
				v_parameters = { ResolvedType(KIsize), nullable(ResolvedType(KString)) };
				break;
			case LibraryIntrinsic::DecodeUtf8:
				v_parameters = { bytes() };
				v_results    = { nullable(ResolvedType(KString)) };
				break;
			case LibraryIntrinsic::PathDirectoryStatus:
				v_parameters = { ResolvedType(KString) };
				v_results    = { ResolvedType(KInteger) };
				break;
			case LibraryIntrinsic::PathReadDirectory:
				v_parameters = { ResolvedType(KString) };
				v_results    = { nullable(arrayOf(KString)) };
				break;
			case LibraryIntrinsic::FileOpen:
			case LibraryIntrinsic::FileOpenWrite:
			case LibraryIntrinsic::FileRead:
			case LibraryIntrinsic::FileWrite:
			case LibraryIntrinsic::FileClose:
			case LibraryIntrinsic::FileCloseChecked:
			case LibraryIntrinsic::FileSeek:
				if (operation == LibraryIntrinsic::FileOpen || operation == LibraryIntrinsic::FileOpenWrite) {
					v_parameters = { ResolvedType(KString) };
				} else if (operation == LibraryIntrinsic::FileRead) {
					v_parameters = { ResolvedType(KUsize) };
					v_results    = { nullable(bytes()) };
				} else if (operation == LibraryIntrinsic::FileSeek) {
					v_parameters.emplace_back(KInteger);
					v_parameters.back().width = 64;
				} else if (operation == LibraryIntrinsic::FileWrite) {
					v_parameters = { bytes() };
				}
				v_results.push_back(nullable(ownerType(fileError(di_signature.enclosingNamespace->members, operation, ib_body))));
				break;
			case LibraryIntrinsic::OwnershipAcquire:
			case LibraryIntrinsic::OwnershipRelease:
			case LibraryIntrinsic::OwnershipDelete:
				v_parameters = { ownerType(objectRoot()) };
				break;
			case LibraryIntrinsic::OwnershipCheckMutation:
				break;
			case LibraryIntrinsic::OwnershipSetCleanup:
				v_parameters = { ResolvedType(KBoolean) };
				break;
		}
		if (di_signature.parameters != v_parameters || di_signature.returns != v_results)
			invalidIntrinsic(ib_body, std::format("expected parameters ({}) and results ({})", typeList(v_parameters), typeList(v_results)));
	}

	const Symbol *Analyzer::entryPoint () const {
		if (program.kind == ProgramKind::Library) return nullptr;
		const SymbolTable &st_entry   = *program.units.front();
		const SymbolScope &ss_globals = st_entry.getGlobals();
		const auto         it_main    = ss_globals.find("main");
		Candidates         v_mains;
		if (it_main != ss_globals.end()) {
			for (const Symbol &sym : it_main->second) {
				if (sym.kind == SymbolKind::Function) v_mains.push_back(&sym);
			}
		}
		if (v_mains.empty()) {
			std::vector<cde::SourceLabel> v_labels;
			if (const std::optional<TokenSpan> &ts_end = st_entry.getSourceUnit().end)
				v_labels.push_back({ .span = *ts_end, .text = "no main was declared in this source" });
			throw cde::ClothDiagnostic(Code::MissingMain, "Executable program requires a main function", std::move(v_labels),
			                           "Declare main in the entry file, or use --kind library to check a library.");
		}
		if (v_mains.size() > 1) {
			std::vector<cde::SourceLabel> v_labels;
			for (const Symbol *sym : v_mains) v_labels.push_back({ .span = sym->name.getSpan(), .text = "main declared here" });
			throw cde::ClothDiagnostic(Code::DuplicateMain, "Executable program must have exactly one main function", std::move(v_labels));
		}
		const Symbol &sym_main = *v_mains.front();
		if (const TypeParameterList *tp_parameters = typeParameters(sym_main))
			throw cde::ClothDiagnostic(Code::InvalidMainParameters, "Main cannot declare type parameters",
			                           { { .span = tp_parameters->getSpan(), .text = "entry-point type parameters" } });
		const CallableSignature &cs_main = *callable(sym_main);
		const DeclarationInfo   &di_main = declarations.at(&sym_main);
		if (!di_main.requiredHeapParameters.empty())
			fail(Code::InvalidHeapOwnership, sym_main.name.getSpan(), "The process entry point receives its arguments by value",
			     di_main.requiredHeapParameters.begin()->second);
		if (di_main.returns.size() > 1) invalidMainReturn(cs_main);
		ResolvedType rt_args(KString);
		rt_args.suffixes.emplace_back(ArraySuffix{});
		if (!di_main.parameters.empty() && di_main.parameters != ResultTypes{ rt_args } && di_main.parameters != ResultTypes{ nullable(rt_args) })
			throw cde::ClothDiagnostic(Code::InvalidMainParameters,
			                           std::format("Main must take no parameters or one {} or {} parameter", rt_args.spelling(), nullable(rt_args).spelling()),
			                           { { .span = sym_main.name.getSpan(), .text = "invalid entry-point parameter list" } });
		if (!di_main.returns.empty()) {
			const ResolvedType &rt_result = di_main.returns.front();
			if (rt_result != ResolvedType(KIsize) && !(rt_result.integer() && rt_result.name == toString(KInteger) && rt_result.width))
				invalidMainReturn(cs_main);
		}
		return &sym_main;
	}

}
