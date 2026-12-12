// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Frontend.rst

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/import_declaration.hpp>
#include <ast/type/type_parameters.hpp>
#include <diagnostics.hpp>
#include <file/source_file.hpp>
#include <lexer/lexer.hpp>
#include <parser/parser.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/native_module.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>
#include <util/unicode_identifier.hpp>
#include <util/utf8.hpp>

namespace cloth::semantic {

	bool Analyzer::inStandardNamespace (const DeclarationInfo &info) const {
		return info.enclosingNamespace && info.enclosingNamespace == program.units[info.file]->findNamespace("std");
	}

	void Analyzer::registerScope (const SymbolScope &scope, const std::size_t file, const Symbol *owner, const Symbol *enclosingNamespace) {
		for (const SymbolScope::value_type &entry : scope) {
			for (const Symbol &sym : entry.second) {
				if (sym.kind == SymbolKind::Type && sym.name.getNameKey() == objectRoot().name.getNameKey())
					fail(Code::InvalidClassMember, sym.name.getSpan(), std::format("{} is the built-in class root", sym.name.getLexeme()));
				program.declarations.emplace(&sym, DeclarationInfo{ .file = file, .owner = owner, .enclosingNamespace = enclosingNamespace });
				if (sym.kind == SymbolKind::Operator) s_operatorNames.insert(sym.name.getNameKey());
				if (!owner && !enclosingNamespace) v_names[file][entry.first].symbols.push_back(&sym);
				if (sym.kind == SymbolKind::Namespace) {
					registerScope(sym.members, file, nullptr, &sym);
					continue;
				}
				if (!owner && sym.kind == SymbolKind::Type && sym.visibility == Visibility::Public && inStandardNamespace(program.declarations.at(&sym))) {
					const auto paths = m_libraryPaths.find(file);
					if (paths != m_libraryPaths.end()) {
						if (entry.first == "Number" && paths->second.contains(NUMERIC_MODULE) && asInterface(&sym) && !typeParameters(sym))
							program.numberInterface = &sym;
						if (entry.first == "Range" && paths->second.contains(RANGE_MODULE) && asStruct(&sym)) program.rangeStruct = &sym;
					}
				}
				if (const auto *intrinsic = asIntrinsicType(&sym)) m_genericOwners.emplace(&intrinsic->self, &sym);
				if (sym.kind == SymbolKind::Constructor && dynamic_cast<const PrimaryConstructorDeclaration *>(callable(sym))) {
					program.declarations.at(owner).primaryConstructor = &sym;
				}
				v_order.push_back(&sym);
				if (const TypeParameterList *parameters = typeParameters(sym)) {
					for (const TypeParameterDeclaration &parameter : parameters->parameters) {
						m_genericOwners.emplace(&parameter, &sym);
						for (const TypeParameterBound &bound : parameter.bounds) {
							if (const ConstructorBound *ctor = std::get_if<ConstructorBound>(&bound.value)) {
								const Symbol &requirement =
								    program.constructorRequirements.emplace_back(SymbolKind::Constructor, Visibility::Public, ctor->declaration.keyword,
									                                             static_cast<const CallableSignature *>(&ctor->declaration), SymbolScope{});
								program.declarations.emplace(&requirement,
								                             DeclarationInfo{ .file = file, .owner = &sym, .enclosingNamespace = enclosingNamespace });
								m_guarantees[&parameter].push_back(&requirement);
								v_order.push_back(&requirement);
							}
						}
					}
				}
				registerScope(sym.members, file, &sym, enclosingNamespace);
			}
		}
	}

	namespace {
		namespace fs = std::filesystem;

		using ModuleDirectory   = std::map<std::string, std::vector<fs::path>>;
		using ModuleDirectories = std::map<fs::path, ModuleDirectory>;
		const SymbolScope noDeclarations;

		std::optional<std::string> moduleFileKey (const fs::path &path) {
			// A directory can also contain native filenames that cannot appear in Cloth source.
			try {
				std::string s_filename = pathUtf8(path.filename());
				if (utf8ValidPrefixLength(s_filename) != s_filename.size()) return std::nullopt;
				const std::string s_extension = lowercaseExtension(path);
				if (!s_filename.ends_with(s_extension)) {
					// Preserve native extension lookup on case-insensitive filesystems.
					fs::path p_lower = path;
					p_lower.replace_extension(s_extension);
					if (std::error_code ec; fs::equivalent(path, p_lower, ec))
						s_filename.replace(s_filename.size() - s_extension.size(), s_extension.size(), s_extension);
				}
				return normalizeIdentifier(s_filename);
			} catch (const fs::filesystem_error &error) {
				if (error.code() != std::errc::illegal_byte_sequence) throw;
			}
			return std::nullopt;
		}

		// Index each directory once using the same name keys as the symbol table.
		// Retain the physical paths since filesystems can store either Unicode spelling.
		fs::path moduleEntry (ModuleDirectories &directories, const fs::path &parent, const std::string &key, bool directory, const TokenSpan &use) {
			if (parent.empty() || !fs::is_directory(parent)) return {};
			const std::pair<ModuleDirectories::iterator, bool> it_parent = directories.try_emplace(parent);
			ModuleDirectory                                   &md_names  = it_parent.first->second;
			if (it_parent.second) {
				std::error_code              ec;
				const fs::directory_iterator di_entries(parent, ec);
				if (ec == std::errc::permission_denied) {
					// Search-only directories still permit opening a known filename.
					directories.erase(it_parent.first);
					const fs::path p_exact = parent / std::u8string(key.begin(), key.end());
					return (directory ? fs::is_directory(p_exact) : fs::is_regular_file(p_exact)) ? p_exact : fs::path{};
				}
				if (ec) throw fs::filesystem_error("Cannot read module directory", parent, ec);
				for (const fs::directory_entry &de_entry : di_entries) {
					if (const std::optional<std::string> opt_key = moduleFileKey(de_entry.path())) md_names[*opt_key].push_back(de_entry.path());
				}
			}
			fs::path   p_match;
			const auto it_entries = md_names.find(key);
			if (it_entries == md_names.end()) return {};
			for (const fs::path &p_entry : it_entries->second) {
				if (directory ? !fs::is_directory(p_entry) : !fs::is_regular_file(p_entry)) continue;
				if (!p_match.empty()) fail(Code::AmbiguousImportSource, use, "Multiple filesystem entries have the same normalized module name");
				p_match = p_entry;
			}
			return p_match;
		}

		using Edge        = std::pair<const ImportDeclaration *, std::size_t>;
		using ImportEdges = std::vector<std::vector<Edge>>;

		void collectCInteropUnits (CheckedProgram &program, const ImportEdges &edges, const std::optional<std::size_t> preludeFile) {
			// A separately compiled provider validates its own C headers with its own include paths.
			std::vector<std::size_t> pending{ 0 };
			if (preludeFile) pending.push_back(*preludeFile);
			std::vector<bool> visited(edges.size());
			while (!pending.empty()) {
				const auto file = pending.back();
				pending.pop_back();
				if (visited[file] || (file && program.nativeModules.contains(file))) continue;
				visited[file]                    = true;
				const auto                 &unit = *program.units[file];
				std::vector<const Symbol *> bindings;
				unit.visitFileDeclarations([&] (const Symbol &symbol) {
					if (symbol.kind == SymbolKind::Function && std::holds_alternative<CInteropBody>(callable(symbol)->executableBody()->value))
						bindings.push_back(&symbol);
				});
				if (unit.getSourceUnit().cPreamble || !bindings.empty()) {
					// Preprocessor directives in one C body can affect later bodies in the same file.
					std::ranges::sort(bindings, {}, [] (const Symbol *symbol) {
						const auto span = symbol->name.getSpan();
						return std::pair{ span.startLine, span.startCol };
					});
					program.cInteropUnits.emplace(file, std::move(bindings));
				}
				for (const auto &edge : edges[file]) pending.push_back(edge.second);
			}
		}

		Candidates visibleSymbols (Candidates symbols, bool includePrivate) {
			if (!includePrivate) std::erase_if(symbols, [] (const Symbol *symbol) { return symbol->visibility != Visibility::Public; });
			return symbols;
		}

		bool bindName (Names &scope, const Token &name, FileNameBinding binding, const Token &use) {
			const auto [entry, inserted] = scope.try_emplace(name.getNameKey(), std::move(binding));
			if (inserted) return true;
			auto &slot = entry->second;
			if (slot.symbols != binding.symbols ||
			    (slot.module && binding.module && (slot.module->exports != binding.module->exports || slot.module->reexports != binding.module->reexports)))
				fail(Code::ImportNameConflict, use.getSpan(), "Conflicting import of '" + name.getLexeme() + "'",
				     slot.module ? slot.module->qualifier : &slot.symbols.front()->name);
			if (slot.module || !binding.module) return false;
			slot.module = binding.module;
			return true;
		}

		bool bindModule (Names &scope, QualifiedScope module) {
			return bindName(scope, *module.qualifier, { .symbols = {}, .module = module }, *module.qualifier);
		}

		bool bindSymbols (Names &scope, Candidates symbols, const Token *selected, const Token &use) {
			if (symbols.empty()) return false;
			const Token &name = selected ? *selected : symbols.front()->name;
			return bindName(scope, name, { .symbols = std::move(symbols) }, use);
		}

		bool bindImport (Names &scope, QualifiedScope module, const ImportDeclaration &declaration, bool deferMissing = false) {
			for (const Token &part : declaration.path.namespaces) {
				auto child = module.nested(part);
				if (!child) {
					if (deferMissing) return false;
					fail(Code::UnknownName, part.getSpan(), "Unknown namespace '" + part.getLexeme() + "'");
				}
				module = *child;
			}
			if (declaration.kind == ImportKind::Module && declaration.path.namespaces.empty() && !declaration.selection) return bindModule(scope, module);
			bool changed = false;
			if (const auto *names = declaration.selection ? std::get_if<ImportSelection::Names>(&declaration.selection->value) : nullptr) {
				for (const Token &t_name : names->names) {
					if (deferMissing && module.find(t_name.getNameKey()).empty()) continue;
					changed |= bindSymbols(scope, module.members(t_name), &t_name, t_name);
				}
			} else {
				for (const auto &[name, group] : *module.exports)
					changed |= bindSymbols(scope, visibleSymbols(module.find(name), module.includePrivate), nullptr, declaration.keyword);
				if (module.reexports)
					for (const auto &[name, binding] : *module.reexports) {
						const Token &member = binding.module ? *binding.module->qualifier : binding.symbols.front()->name;
						changed |= bindName(scope, member, binding, declaration.keyword);
					}
			}
			return changed;
		}
	}

	Candidates QualifiedScope::find (const std::string &key) const {
		if (const auto it = exports->find(key); it != exports->end()) {
			Candidates result;
			for (const Symbol &symbol : it->second) result.push_back(&symbol);
			return result;
		}
		if (reexports)
			if (const auto it = reexports->find(key); it != reexports->end()) return it->second.symbols;
		return {};
	}

	Candidates QualifiedScope::members (const Token &name) const {
		auto found = find(name.getNameKey());
		if (found.empty()) {
			if (includePrivate)
				fail(Code::UnknownName, name.getSpan(), std::format("Namespace '{}' has no declaration named '{}'", qualifier->getLexeme(), name.getLexeme()));
			fail(Code::ImportNameNotFound, name.getSpan(), "Unknown imported name '" + name.getLexeme() + "'");
		}
		const Token &first   = found.front()->name;
		auto         visible = visibleSymbols(std::move(found), includePrivate);
		if (visible.empty()) fail(Code::ImportPrivateName, name.getSpan(), "'" + name.getLexeme() + "' is private", &first);
		return visible;
	}

	const Symbol *QualifiedScope::typeRoot (const Token &name, bool nested) const {
		const auto  dot  = name.getLexeme().find(toString(ODot));
		const Token root = dot == std::string::npos ? name : Token(name.getLexeme().substr(0, dot), TokenType::Identifier, name.getSpan());
		for (const Symbol *symbol : members(root))
			if (symbol->kind == SymbolKind::Type || (nested && symbol->kind == SymbolKind::State)) return symbol;
		return nullptr;
	}

	std::optional<QualifiedScope> QualifiedScope::nested (const Token &name) const {
		if (reexports) {
			const auto child = reexports->find(name.getNameKey());
			if (child != reexports->end() && child->second.module) return child->second.module;
		}
		const auto symbols = find(name.getNameKey());
		if (symbols.empty() || symbols.front()->kind != SymbolKind::Namespace) return {};
		const Symbol &space = *symbols.front();
		// Private access descends through this file's declarations.
		return QualifiedScope{ .qualifier = &space.name, .exports = &space.members, .includePrivate = includePrivate && exports->contains(name.getNameKey()) };
	}

	QualifiedScope Analyzer::namespaceScope (const Symbol &space, std::size_t file) const {
		const bool   local   = program.declarations.at(&space).file == file;
		const Names *imports = nullptr;
		if (local) {
			if (const auto it = m_localNamespaceImports.find(&space); it != m_localNamespaceImports.end()) imports = it->second;
		}
		return { .qualifier = &space.name, .exports = &space.members, .includePrivate = local, .reexports = imports };
	}

	std::optional<QualifiedScope> Analyzer::declaredNamespace (const Candidates &symbols, std::size_t file) const {
		if (symbols.empty() || symbols.front()->kind != SymbolKind::Namespace) return {};
		return namespaceScope(*symbols.front(), file);
	}

	std::optional<QualifiedScope> Analyzer::lookupScope (const Symbol &context, const std::vector<Token> &path) const {
		if (path.empty()) return {};
		const auto                   &info = program.declarations.at(&context);
		const std::string            &name = path.front().getNameKey();
		std::optional<QualifiedScope> scope;
		for (const Symbol *space = info.enclosingNamespace; space; space = program.declarations.at(space).enclosingNamespace) {
			const QualifiedScope lexical = namespaceScope(*space, info.file);
			scope                        = lexical.nested(path.front());
			if (scope) break;
			if (!lexical.find(name).empty()) return {};
		}
		if (!scope) {
			const auto binding = v_names[info.file].find(name);
			if (binding == v_names[info.file].end()) return {};
			scope = binding->second.module;
			if (!scope) scope = declaredNamespace(binding->second.symbols, info.file);
		}
		for (std::size_t i = 1; scope && i < path.size(); ++i) scope = scope->nested(path[i]);
		return scope;
	}

	void Analyzer::installNamespaceImports (const std::size_t file, Names &scope, NamespaceImports &imports) {
		for (auto &[name, imported] : imports) {
			QualifiedScope view{ .qualifier = &imported.name, .exports = &noDeclarations, .reexports = &imported.members };
			const auto     binding = scope.find(name);
			if (binding != scope.end() && !binding->second.symbols.empty() && binding->second.symbols.front()->kind == SymbolKind::Namespace) {
				const Symbol        &space    = *binding->second.symbols.front();
				const QualifiedScope declared = namespaceScope(space, file);
				if (declared.includePrivate) {
					view.exports                    = declared.exports;
					view.includePrivate             = true;
					m_localNamespaceImports[&space] = &imported.members;
				}
				// A namespace already visible in full keeps its members and checks imported names for conflicts.
				for (const auto &[member, group] : space.members)
					bindSymbols(imported.members, visibleSymbols(declared.find(member), declared.includePrivate), nullptr, imported.name);
				binding->second.module = view;
			} else {
				bindModule(scope, view);
			}
			installNamespaceImports(file, imported.members, imported.children);
		}
	}

	void Analyzer::loadImports (const NativeModules &modules) {
		namespace fs = std::filesystem;

		struct ImportRoot {
			const fs::path &path;
			bool            standardLibrary;
		};

		ImportEdges                                                    v_edges;
		std::vector<std::pair<std::size_t, const ImportDeclaration *>> namespaceOpenings;
		std::optional<std::size_t>                                     preludeFile;
		using SourceOwner      = std::optional<std::string>;
		using SourceKey        = std::pair<fs::path, SourceOwner>;
		const auto sourceOwner = [&] (const std::string &name) -> SourceOwner {
			if (modules.sourceImports.contains(name)) return name;
			return std::nullopt;
		};
		std::map<SourceKey, std::size_t> m_files;
		ModuleDirectories                m_directories;
		const SourceFile                *sf_entry      = program.units.front()->getSourceUnit().getSource();
		const fs::path                  &p_libraryRoot = program.standardLibraryRoot;
		fs::path                         p_entryRoot;
		std::vector<SourceKey>           sourceContexts;
		std::map<fs::path, std::string>  m_moduleNames;
		for (const auto &[name, path] : modules.imports) {
			if (!m_moduleNames.emplace(fs::canonical(path), name).second)
				throw cde::ClothDiagnostic(Code::InvalidCompilationRequest, "A library source has multiple module names");
		}
		if (!modules.name.empty()) program.nativeModules.emplace(0, modules.name);
		if (sf_entry && !sf_entry->getPath().empty() && sf_entry->getPath() != "<input>") {
			const fs::path p_entry = fs::weakly_canonical(fs::absolute(sf_entry->getPath()));
			p_entryRoot            = p_entry.parent_path();
			m_files.emplace(SourceKey{ p_entry, sourceOwner({}) }, 0);
			if (!p_libraryRoot.empty() && p_entry.lexically_relative(fs::weakly_canonical(p_libraryRoot)) == CONSOLE_MODULE)
				m_libraryPaths[0].insert(std::string(CONSOLE_MODULE));

			if (m_moduleNames.contains(p_entry)) throw cde::ClothDiagnostic(Code::InvalidCompilationRequest, "An external library refers to the entry source");
		}
		sourceContexts.emplace_back(p_entryRoot, sourceOwner({}));
		for (const auto module : { NUMERIC_MODULE, PRIMITIVE_MODULE, RANGE_MODULE, PRELUDE_MODULE }) {
			if (p_libraryRoot.empty() || !fs::is_regular_file(p_libraryRoot / module)) continue;
			const fs::path path       = fs::canonical(p_libraryRoot / module);
			const auto [it, inserted] = m_files.emplace(SourceKey{ path, {} }, program.units.size());
			m_libraryPaths[it->second].insert(std::string(module));
			if (inserted) {
				Lexer lexer{ SourceFile(path) };
				program.units.emplace_back(std::make_unique<SymbolTable>(Parser(std::move(lexer)).parse()));
				sourceContexts.emplace_back(p_libraryRoot, std::nullopt);
			}
			if (module == PRELUDE_MODULE) {
				preludeFile                  = it->second;
				sourceContexts[*preludeFile] = { p_libraryRoot, std::nullopt };
			}
		}
		const auto loadUnit = [&] (const fs::path &path, const fs::path &sourceRoot, const SourceOwner &importer) {
			const auto module = m_moduleNames.find(path);
			const auto owner  = module == m_moduleNames.end() ? importer : sourceOwner(module->second);
			// A shared source can resolve a generated import differently in two native modules.
			const auto [file, inserted] = m_files.emplace(SourceKey{ path, owner }, program.units.size());
			if (inserted) {
				if (module != m_moduleNames.end()) program.nativeModules.emplace(file->second, module->second);
				sourceContexts.emplace_back(module != m_moduleNames.end() ? path.parent_path() : sourceRoot, owner);
				Lexer lexer{ SourceFile(path) };
				program.units.emplace_back(std::make_unique<SymbolTable>(Parser(std::move(lexer)).parse()));
			}
			return file->second;
		};
		// A prebuilt may still call a manifest dependency that the current source no longer imports.
		if (modules.recordExternInterfaces) {
			for (const auto &[path, name] : m_moduleNames) loadUnit(path, path.parent_path(), std::nullopt);
		}
		for (std::size_t st_file = 0; st_file < program.units.size(); ++st_file) {
			v_names.emplace_back();
			v_edges.emplace_back();
			const SymbolTable &st_unit = *program.units[st_file];
			registerScope(st_unit.getGlobals(), st_file, nullptr);
			const auto [p_sourceRoot, owner]  = sourceContexts[st_file];
			const auto              sourceMap = owner ? modules.sourceImports.find(*owner) : modules.sourceImports.end();
			std::vector<ImportRoot> v_roots;
			if (std::error_code ec_root; p_libraryRoot.empty() || !fs::equivalent(p_sourceRoot, p_libraryRoot, ec_root))
				v_roots.push_back({ .path = p_sourceRoot, .standardLibrary = false });
			if (!p_libraryRoot.empty()) v_roots.push_back({ .path = p_libraryRoot, .standardLibrary = true });
			for (const ImportDeclaration &id_import : st_unit.getSourceUnit().imports) {
				if (id_import.kind == ImportKind::NamespaceOpening) {
					namespaceOpenings.emplace_back(st_file, &id_import);
					continue;
				}
				if (id_import.path.root) {
					v_edges[st_file].emplace_back(&id_import, st_file);
					continue;
				}
				if (p_sourceRoot.empty()) {
					fail(Code::MissingImportContext, id_import.path.getSpan(), "A source path is required to resolve imports");
				}
				fs::path    p_target;
				fs::path    registered;
				std::string s_libraryPath;
				const auto &v_parts = id_import.path.components;
				if (v_parts.size() == 1 && !m_libraryPaths.contains(st_file)) {
					const auto it_module = modules.imports.find(v_parts.front().getNameKey());
					if (it_module != modules.imports.end()) p_target = fs::canonical(it_module->second);
					if (sourceMap != modules.sourceImports.end() && p_sourceRoot != p_libraryRoot) {
						const auto mapped = sourceMap->second.find(v_parts.front().getNameKey());
						if (mapped != sourceMap->second.end()) registered = fs::canonical(mapped->second);
					}
				}
				for (const ImportRoot &ir_root : v_roots) {
					if (!p_target.empty()) break;
					if (id_import.kind == ImportKind::StandardComponent && !ir_root.standardLibrary) continue;
					fs::path p_directory = ir_root.path;
					for (std::size_t st_index = 0; st_index + 1 < v_parts.size() && !p_directory.empty(); ++st_index) {
						const Token &t_part = v_parts[st_index];
						p_directory         = moduleEntry(m_directories, p_directory, t_part.getNameKey(), true, t_part.getSpan());
					}
					if (p_directory.empty()) continue;
					for (const char *extension : { ".co", ".clib" }) {
						const fs::path candidate =
						    moduleEntry(m_directories, p_directory, v_parts.back().getNameKey() + extension, false, id_import.path.getSpan());
						if (candidate.empty()) continue;
						if (!p_target.empty()) fail(Code::AmbiguousImportSource, id_import.path.getSpan(), "Both .co and .clib match this import");
						p_target = fs::canonical(candidate);
						if (ir_root.standardLibrary) {
							for (const Token &t_part : v_parts) {
								if (!s_libraryPath.empty()) s_libraryPath += '/';
								s_libraryPath += t_part.getNameKey();
							}
							s_libraryPath += extension;
						}
					}
				}
				if (!registered.empty()) {
					if (!p_target.empty() && p_target != registered)
						fail(Code::AmbiguousImportSource, id_import.path.getSpan(),
						     std::format("Module '{}' matches both '{}' and '{}'", id_import.path.getSpelling(), pathUtf8(p_target), pathUtf8(registered)));
					p_target = registered;
				}
				if (v_parts.size() == 1 && v_parts.front().getNameKey() == "std" && (p_target.empty() || !s_libraryPath.empty())) {
					fail(Code::ImportedSourceNotFound, id_import.path.getSpan(), "Import a standard library component such as 'using std::math;'");
				}
				if (p_target.empty()) {
					fail(Code::ImportedSourceNotFound, id_import.path.getSpan(), "Cannot find source for '" + id_import.path.getSpelling() + "'");
				}
				const auto file = loadUnit(p_target, s_libraryPath.empty() ? p_sourceRoot : p_libraryRoot, s_libraryPath.empty() ? owner : std::nullopt);
				if (!s_libraryPath.empty()) m_libraryPaths[file].insert(std::move(s_libraryPath));
				v_edges[st_file].emplace_back(&id_import, file);
			}
		}
		collectCInteropUnits(program, v_edges, preludeFile);
		v_reexports.resize(v_edges.size());

		struct PendingImport {
			std::size_t              file;
			const ImportDeclaration *declaration;
			QualifiedScope           source;
		};

		std::vector<PendingImport> imports;
		std::vector<PendingImport> publicImports;
		for (std::size_t file = 0; file < v_edges.size(); ++file) {
			for (const auto &[declaration, target] : v_edges[file]) {
				const ImportPath &path = declaration->path;
				QualifiedScope    source{ .qualifier      = path.root ? &*path.root : &path.components.back(),
				                          .exports        = &program.units[target]->getGlobals(),
				                          .includePrivate = path.root && !declaration->visibility,
				                          .reexports      = path.root ? nullptr : &v_reexports[target] };
				if (declaration->kind == ImportKind::StandardComponent) {
					const Symbol *space = program.units[target]->findNamespace("std");
					source.exports      = space ? &space->members : &noDeclarations;
				}
				imports.push_back({ file, declaration, source });
				if (declaration->visibility) publicImports.push_back(imports.back());
			}
		}
		// Public selections may cross several files, including cycles. Each pass only adds original declarations.
		bool changed;
		do {
			changed = false;
			for (const auto &entry : publicImports)
				if (bindImport(v_reexports[entry.file], entry.source, *entry.declaration, true)) changed = true;
		} while (changed);
		// A public selection also publishes a file-level name, even when used through a namespace locally.
		for (std::size_t file = 0; file < v_reexports.size(); ++file) {
			for (const auto &[name, published] : v_reexports[file]) {
				const auto local = v_names[file].find(name);
				if (local != v_names[file].end() && local->second.symbols != published.symbols) {
					const Token &original = local->second.symbols.front()->name;
					fail(Code::ImportNameConflict, original.getSpan(), "Conflicting import of '" + original.getLexeme() + "'",
					     &published.symbols.front()->name);
				}
			}
		}
		for (const auto &entry : imports) {
			const ImportDeclaration &declaration = *entry.declaration;
			Names                   *destination = &v_names[entry.file];
			std::span<const Token>   path        = declaration.path.namespaces;
			if (declaration.kind == ImportKind::StandardComponent) path = std::span(declaration.path.components).first(1);
			if (!path.empty()) {
				NamespaceImports *level = &m_namespaceImports[entry.file];
				for (const Token &part : path) {
					auto &space = level->try_emplace(part.getNameKey(), part).first->second;
					destination = &space.members;
					level       = &space.children;
				}
			}
			bindImport(*destination, entry.source, declaration);
		}
		for (auto &[file, namespaces] : m_namespaceImports) installNamespaceImports(file, v_names[file], namespaces);
		// Opening an existing scope changes name lookup without adding an edge to the source graph.
		for (const auto &[file, opening] : namespaceOpenings) {
			Names                        &names   = v_names[file];
			const Token                  &root    = opening->path.components.front();
			const auto                    binding = names.find(root.getNameKey());
			std::optional<QualifiedScope> source;
			if (binding != names.end()) {
				source = binding->second.module;
				if (!source) source = declaredNamespace(binding->second.symbols, file);
			}
			if (!source) {
				if (binding == names.end() && root.getNameKey() == "std")
					fail(Code::UnknownName, root.getSpan(), "Opening 'std' requires a component import such as 'using std::math;'");
				fail(Code::UnknownName, root.getSpan(), "Unknown namespace '" + root.getLexeme() + "'");
			}
			bindImport(names, *source, *opening);
		}
		if (preludeFile) {
			// Install defaults after explicit imports have resolved, including their ordinary conflicts.
			const auto imports = m_namespaceImports.find(*preludeFile);
			for (const auto &[name, binding] : v_names[*preludeFile]) {
				// Each file assembles std from its own block and component imports.
				if (name == "std" &&
				    ((imports != m_namespaceImports.end() && imports->second.contains(name)) || program.units[*preludeFile]->findNamespace(name)))
					continue;
				FileNameBinding shared{ .symbols = {}, .fromPrelude = true, .module = binding.symbols.empty() ? binding.module : std::nullopt };
				for (const Symbol *symbol : binding.symbols)
					if (symbol->visibility == Visibility::Public) shared.symbols.push_back(symbol);
				if (shared.symbols.empty() && !shared.module) continue;
				for (Names &scope : v_names) scope.try_emplace(name, shared);
			}
		}
	}

}
