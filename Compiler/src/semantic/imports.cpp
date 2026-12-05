// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Frontend.rst

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <optional>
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

		void Analyzer::registerScope (const SymbolScope &scope, const std::size_t file, const Symbol *owner) {
				for (const SymbolScope::value_type &entry : scope) {
						for (const Symbol &sym : entry.second) {
								if (sym.kind == SymbolKind::Type && sym.name.getNameKey() == objectRoot().name.getNameKey())
										fail(Code::InvalidClassMember, sym.name.getSpan(), std::format("{} is the built-in class root", sym.name.getLexeme()));
								declarations.emplace(&sym, DeclarationInfo{ .file = file, .owner = owner });
								if (!owner && entry.first == "Number" && sym.visibility == Visibility::Public && asInterface(&sym) && !typeParameters(sym) &&
								    !program.standardLibraryRoot.empty()) {
										const SourceFile *sf_source = program.units[file]->getSourceUnit().getSource();
										std::error_code   ec_file;
										if (sf_source && std::filesystem::equivalent(sf_source->getPath(), program.standardLibraryRoot / NUMERIC_MODULE, ec_file))
												program.numberInterface = &sym;
								}
								if (const auto *intrinsic = asIntrinsicType(&sym)) m_genericOwners.emplace(&intrinsic->self, &sym);
								if (sym.kind == SymbolKind::Constructor && dynamic_cast<const PrimaryConstructorDeclaration *>(callable(sym))) {
										declarations.at(owner).primaryConstructor = &sym;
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
																declarations.emplace(&requirement, DeclarationInfo{ .file = file, .owner = &sym });
																m_guarantees[&parameter].push_back(&requirement);
																v_order.push_back(&requirement);
														}
												}
										}
								}
								if (!owner) {
										v_names[file][entry.first].symbols.push_back(&sym);
								}
								registerScope(sym.members, file, &sym);
						}
				}
		}

		namespace {
				namespace fs = std::filesystem;

				using ModuleDirectory   = std::map<std::string, std::vector<fs::path>>;
				using ModuleDirectories = std::map<fs::path, ModuleDirectory>;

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
								for (const auto &[name, symbols] : unit.getGlobals())
										for (const Symbol &symbol : symbols)
												if (symbol.kind == SymbolKind::Function && std::holds_alternative<CInteropBody>(callable(symbol)->executableBody()->value))
														bindings.push_back(&symbol);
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

				void bindImport (Names &scope, const SymbolScope &exports, const ImportDeclaration &declaration) {
						const auto importName = [&] (const std::string &name, const Token &use, const bool explicitName) {
								const auto it = exports.find(name);
								if (it == exports.end()) {
										fail(Code::ImportNameNotFound, use.getSpan(), "Unknown imported name '" + use.getLexeme() + "'");
								}
								Candidates v_public;
								for (const Symbol &sym : it->second) {
										if (sym.visibility == Visibility::Public) {
												v_public.push_back(&sym);
										}
								}
								if (v_public.empty()) {
										if (explicitName) {
												fail(Code::ImportPrivateName, use.getSpan(), "'" + use.getLexeme() + "' is private", &it->second.front().name);
										}
										return;
								}
								Candidates &v_slot = scope[name].symbols;
								if (!v_slot.empty() && v_slot != v_public) {
										const std::string &s_spelling = explicitName ? use.getLexeme() : v_public.front()->name.getLexeme();
										fail(Code::ImportNameConflict, use.getSpan(), "Conflicting import of '" + s_spelling + "'", &v_slot.front()->name);
								}
								v_slot = std::move(v_public);
						};
						if (const ImportSelection::Names *names = std::get_if<ImportSelection::Names>(&declaration.selection.value)) {
								for (const Token &t_name : names->names) {
										importName(t_name.getNameKey(), t_name, true);
								}
						} else {
								for (const SymbolScope::value_type &entry : exports) {
										importName(entry.first, declaration.keyword, false);
								}
						}
				}

		}

		void Analyzer::loadImports (const NativeModules &modules) {
				namespace fs = std::filesystem;

				struct ImportRoot {
						const fs::path &path;
						bool            standardLibrary;
				};

				ImportEdges                v_edges;
				std::optional<std::size_t> preludeFile;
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
				for (const auto module : { NUMERIC_MODULE, PRIMITIVE_MODULE, PRELUDE_MODULE }) {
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
								if (p_sourceRoot.empty()) {
										fail(Code::MissingImportContext, id_import.path.getSpan(), "A source path is required to resolve imports");
								}
								fs::path    p_target;
								fs::path    registered;
								std::string s_libraryPath;
								const auto &v_parts = id_import.path.components;
								if (v_parts.size() == 1 && st_file != preludeFile) {
										const auto it_module = modules.imports.find(v_parts.front().getNameKey());
										if (it_module != modules.imports.end()) p_target = fs::canonical(it_module->second);
										if (sourceMap != modules.sourceImports.end() && !m_libraryPaths.contains(st_file) && p_sourceRoot != p_libraryRoot) {
												const auto mapped = sourceMap->second.find(v_parts.front().getNameKey());
												if (mapped != sourceMap->second.end()) registered = fs::canonical(mapped->second);
										}
								}
								for (const ImportRoot &ir_root : v_roots) {
										if (!p_target.empty()) break;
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
								if (p_target.empty()) {
										fail(Code::ImportedSourceNotFound, id_import.path.getSpan(), "Cannot find source for '" + id_import.path.getSpelling() + "'");
								}
								const auto file = loadUnit(p_target, p_sourceRoot, s_libraryPath.empty() ? owner : std::nullopt);
								if (!s_libraryPath.empty()) m_libraryPaths[file].insert(std::move(s_libraryPath));
								v_edges[st_file].emplace_back(&id_import, file);
						}
				}
				collectCInteropUnits(program, v_edges, preludeFile);
				for (std::size_t file = 0; file < v_edges.size(); ++file) {
						for (const auto &[declaration, target] : v_edges[file]) bindImport(v_names[file], program.units[target]->getGlobals(), *declaration);
				}
				if (preludeFile) {
						// Install defaults after explicit imports have resolved, including their ordinary conflicts.
						for (const auto &[name, binding] : v_names[*preludeFile]) {
								FileNameBinding shared{ .symbols = {}, .fromPrelude = true };
								for (const Symbol *symbol : binding.symbols)
										if (symbol->visibility == Visibility::Public) shared.symbols.push_back(symbol);
								if (shared.symbols.empty()) continue;
								for (Names &scope : v_names) scope.try_emplace(name, shared);
						}
				}
		}

}
