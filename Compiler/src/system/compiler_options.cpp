// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/Flags.rst

#include <backend/backend.hpp>

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <ostream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <diagnostics.hpp>
#include <lexer/lexer.hpp>
#include <semantic/program_kind.hpp>
#include <system/compiler_options.hpp>
#include <token/token.hpp>

#ifdef _WIN32
#		include <errhandlingapi.h>
#		include <libloaderapi.h>
#		include <minwindef.h>
#		include <system_error>
#elif defined(__APPLE__)
#		include <cstdint>

#		include <mach-o/dyld.h>
#endif

namespace cloth::sys {
		namespace {
				constexpr char EMIT_KINDS[] = "object, assembly, or llvm-ir";

				struct OutputFormat {
						std::string_view  name;
						backend::EmitKind kind;
						std::string_view  extension;
				};

				constexpr OutputFormat OUTPUT_FORMATS[] = {
						{ .name = "object", .kind = backend::EmitKind::Object, .extension = ".o" },
						{ .name = "assembly", .kind = backend::EmitKind::Assembly, .extension = ".s" },
						{ .name = "llvm-ir", .kind = backend::EmitKind::LlvmIr, .extension = ".ll" },
				};

				std::filesystem::path compilerExecutable () {
#ifdef _WIN32
						std::wstring path(MAX_PATH, L'\0');
						for (;;) {
								const DWORD length = GetModuleFileNameW(nullptr, path.data(), path.size());
								if (length == 0) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Could not locate the Cloth compiler");
								if (length < path.size()) {
										path.resize(length);
										return std::filesystem::canonical(path);
								}
								path.resize(path.size() * 2);
						}
#elif defined(__APPLE__)
						std::uint32_t size = 0;
						_NSGetExecutablePath(nullptr, &size);
						std::vector<char> path(size);
						if (_NSGetExecutablePath(path.data(), &size) != 0) throw std::runtime_error("Could not locate the Cloth compiler");
						return std::filesystem::canonical(path.data());
#else
						return std::filesystem::canonical("/proc/self/exe");
#endif
				}

				std::string moduleName (std::string_view name, std::string_view option) {
						try {
								const std::vector<Token> v_tokens = Lexer(std::string(name)).scanTokens();
								if (v_tokens.size() == 2 && v_tokens.front().getType() == TokenType::Identifier && v_tokens.front().getLexeme() == name)
										return v_tokens.front().getNameKey();
						} catch (const cde::SyntaxException &) {
								// A tokenization failure in an option value uses the same driver diagnostic.
						}
						throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidOptionValue, std::format("{} requires a Cloth identifier as the module name", option));
				}
		}

		CompilerOptions::CompilerOptions (const int argc, const char *const argv[]) {
				buildDefaults();

				for (int index = 1; index < argc; ++index) {
						const std::string_view s_argument = argv[index];
						const auto             bi_flag    = std::ranges::find(v_compilerFlags, s_argument, &CompilerFlag::s_flag);
						if (bi_flag == v_compilerFlags.end()) {
								if (s_argument.starts_with('-')) {
										throw cde::ClothDiagnostic(cde::DiagnosticCode::UnknownOption, std::format("Unknown option '{}'", s_argument));
								}
								throw cde::ClothDiagnostic(cde::DiagnosticCode::TooManyArguments, std::format("Unexpected positional argument '{}'", s_argument));
						}

						if (const auto *rr_value = std::get_if<CompilerFlag::Value>(&bi_flag->v_action)) {
								if (index + 1 == argc || argv[index + 1][0] == '\0') {
										throw cde::ClothDiagnostic(cde::DiagnosticCode::MissingOptionValue, bi_flag->s_flag + " requires " + rr_value->s_description);
								}
								rr_value->f_func(argv[++index]);
						} else {
								std::get<std::function<void()>>(bi_flag->v_action)();
						}
				}
				if (action == DriverAction::Help || action == DriverAction::Version) return;
				if (action == DriverAction::PrintTarget) {
						std::string_view s_conflictingFlag;
						if (p_sourcePath)
								s_conflictingFlag = "--src";
						else if (!s_emitFlag.empty())
								s_conflictingFlag = s_emitFlag;
						else if (i_lexer != 0)
								s_conflictingFlag = i_lexer == 1 ? "-l" : "-L";
						if (!s_conflictingFlag.empty())
								throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                           std::format("--print-target is incompatible with {}", s_conflictingFlag));
				}
				if (modules.recordExternInterfaces && (!p_sourcePath || i_lexer))
						throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest, "--record-extern-interfaces requires a checked --src PATH");
				for (const auto &[owner, imports] : modules.sourceImports) {
						if (!p_sourcePath || i_lexer || (!owner.empty() && !modules.imports.contains(owner)))
								throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                           "--source-module requires a checked source and a declared --extern for a qualified owner");
				}
				if ((!cInputs.sources.empty() || !cInputs.includeDirectories.empty()) && (action == DriverAction::PrintTarget || i_lexer))
						throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest, "C inputs require a checked --src PATH");
				if (!modules.name.empty()) {
						if (kind != ProgramKind::Library)
								throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest, "--module-name is only valid for library builds");
						if (modules.imports.contains(modules.name))
								throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                           std::format("Library '{}' cannot depend on itself through --extern", modules.name));
				}
				if (!s_emitFlag.empty()) {
						if (kind == ProgramKind::Library && modules.name.empty())
								throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                           std::format("{} requires --module-name for library output", s_emitFlag));
						if (i_lexer != 0)
								throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                           std::format("{} is incompatible with lexer-only mode (-l or -L)", s_emitFlag));
				}
				if (action == DriverAction::Compile && !p_sourcePath)
						throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
						                           std::format("{} requires --src PATH", s_emitFlag.empty() ? "compilation" : s_emitFlag));
				if (p_sourcePath && !s_emitFlag.empty() && !p_outputPath) {
						const auto *const format = std::ranges::find(OUTPUT_FORMATS, emitKind, &OutputFormat::kind);
						p_outputPath.emplace(*p_sourcePath).replace_extension(format->extension);
				}
				if (p_sourcePath && !i_lexer && standardLibraryRoot.empty()) standardLibraryRoot = compilerExecutable().parent_path() / "lib/cloth/stdlib";
		}

		void CompilerOptions::addFlag (const CompilerFlag &flag) {
				v_compilerFlags.push_back(flag);
		}

		void CompilerOptions::printHelp (std::ostream &output) const {
				output << "Usage\n"
				          "  cloth [options] --src PATH\n"
				          "  cloth --print-target [--target-bits 32|64]\n"
				          "  cloth --help\n"
				          "  cloth --version\n\n"
				          "Options\n";
				for (const CompilerFlag &flag : v_compilerFlags) {
						std::string usage = flag.s_flag;
						if (const auto *value = std::get_if<CompilerFlag::Value>(&flag.v_action)) usage += std::format(" <{}>", value->s_description);
						output << std::format("  {:<32}  {}\n", usage, flag.s_help);
				}
		}

		// TODO: Allow comma separated lists of source files to use all at the same time? ie "path1","path2"
		// TODO: "path1","path" "path3" fails as path3 is seen as another arg.
		void CompilerOptions::buildDefaults () {
				addFlag({ .s_flag = "--help", .s_help = "Show this help.", .v_action = [this] { action = DriverAction::Help; } });
				addFlag({ .s_flag = "--version", .s_help = "Print the compiler version.", .v_action = [this] { action = DriverAction::Version; } });
				addFlag({ .s_flag = "--print-target", .s_help = "Print the target triple.", .v_action = [this] { action = DriverAction::PrintTarget; } });
				addFlag({ .s_flag = "--record-extern-interfaces", .s_help = "Record the native interfaces of external libraries.", .v_action = [this] {
						         modules.recordExternInterfaces = true;
				         } });
				addFlag({ .s_flag   = "--module-name",
				          .s_help   = "Name the library being compiled.",
				          .v_action = CompilerFlag::Value{ .s_description = "a library name",
				                                           .f_func        = [this] (std::string_view name) { modules.name = moduleName(name, "--module-name"); } } });
				addFlag(
				    { .s_flag   = "--extern",
				      .s_help   = "Bind a separately compiled library to its source.",
				      .v_action = CompilerFlag::Value{ .s_description = "NAME=SOURCE", .f_func = [this] (std::string_view binding) {
						                                      const auto st_equal = binding.find('=');
						                                      if (st_equal == binding.npos || st_equal == 0 || st_equal + 1 == binding.size())
								                                      throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidOptionValue, "--extern requires NAME=SOURCE");
						                                      const auto name = binding.substr(0, st_equal);
						                                      const auto path = binding.substr(st_equal + 1);
						                                      if (!modules.imports.emplace(moduleName(name, "--extern"), std::u8string(path.begin(), path.end())).second)
								                                      throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                                                                 std::format("Duplicate --extern module name '{}'", name));
				                                      } } });
				addFlag({ .s_flag   = "--source-module",
				          .s_help   = "Bind an import to a source compiled with its owner.",
				          .v_action = CompilerFlag::Value{ .s_description = "[OWNER.]NAME=SOURCE", .f_func = [this] (std::string_view binding) {
						                                          const auto equal = binding.find('=');
						                                          if (equal == binding.npos || !equal || equal + 1 == binding.size())
								                                          throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidOptionValue,
								                                                                     "--source-module requires [OWNER.]NAME=SOURCE");
						                                          auto        name = binding.substr(0, equal);
						                                          std::string owner;
						                                          if (const auto dot = name.find('.'); dot != name.npos) {
								                                          owner = moduleName(name.substr(0, dot), "--source-module");
								                                          name.remove_prefix(dot + 1);
						                                          }
						                                          const auto path                 = binding.substr(equal + 1);
						                                          const auto [existing, inserted] = modules.sourceImports[owner].emplace(
						                                              moduleName(name, "--source-module"), std::u8string(path.begin(), path.end()));
						                                          if (!inserted)
								                                          throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest,
								                                                                     std::format("Duplicate source module '{}' at '{}' and '{}'",
								                                                                                 binding.substr(0, equal), pathUtf8(existing->second), path));
				                                          } } });
				addFlag({ .s_flag   = "--kind",
				          .s_help   = "Select the program kind (library by default).",
				          .v_action = CompilerFlag::Value{ .s_description = "library or executable", .f_func = [this] (const std::string_view kindName) {
						                                          if (kindName == "library")
								                                          kind = ProgramKind::Library;
						                                          else if (kindName == "executable")
								                                          kind = ProgramKind::Executable;
						                                          else
								                                          throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidOptionValue,
								                                                                     "--kind requires library or executable");
				                                          } } });
				addFlag({ .s_flag   = "--target-bits",
				          .s_help   = "Set the target pointer width.",
				          .v_action = CompilerFlag::Value{ .s_description = "32 or 64", .f_func = [this] (const std::string_view bits) {
						                                          if (bits == "32")
								                                          targetLayout.sizeBits = 32;
						                                          else if (bits == "64")
								                                          targetLayout.sizeBits = 64;
						                                          else
								                                          throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidOptionValue,
								                                                                     "--target-bits requires 32 or 64");
				                                          } } });
				addFlag({ .s_flag   = "--stdlib",
				          .s_help   = "Set the standard library source directory.",
				          .v_action = CompilerFlag::Value{ .s_description = "a directory", .f_func = [this] (const std::string_view path) {
						                                          standardLibraryRoot = std::u8string(path.begin(), path.end());
				                                          } } });
				addFlag({ .s_flag   = "--c-include",
				          .s_help   = "Add a C header search directory.",
				          .v_action = CompilerFlag::Value{ .s_description = "a directory", .f_func = [this] (std::string_view path) {
						                                          cInputs.includeDirectories.emplace_back(std::u8string(path.begin(), path.end()));
				                                          } } });
				addFlag({ .s_flag   = "--c-source",
				          .s_help   = "Compile a companion C source into this object.",
				          .v_action = CompilerFlag::Value{ .s_description = "a file path", .f_func = [this] (std::string_view path) {
						                                          cInputs.sources.emplace_back(std::u8string(path.begin(), path.end()));
				                                          } } });
				addFlag({ .s_flag = "-l", .s_help = "Scan tokens and exit silently.", .v_action = [this] { i_lexer = 1; } });
				addFlag({ .s_flag = "-L", .s_help = "Print the token table and exit.", .v_action = [this] { i_lexer = 2; } });
				addFlag({ .s_flag   = "--src",
				          .s_help   = "Select the entry source file.",
				          .v_action = CompilerFlag::Value{ .s_description = "a file path", .f_func = [this] (const std::string_view path) {
						                                          p_sourcePath.emplace(std::u8string(path.begin(), path.end()));
				                                          } } });
				addFlag({ .s_flag   = "--emit",
				          .s_help   = "Choose the output format.",
				          .v_action = CompilerFlag::Value{ .s_description = EMIT_KINDS, .f_func = [this] (const std::string_view name) {
						                                          const auto *const format = std::ranges::find(OUTPUT_FORMATS, name, &OutputFormat::name);
						                                          if (format == std::end(OUTPUT_FORMATS))
								                                          throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidOptionValue,
								                                                                     std::format("--emit requires {}", EMIT_KINDS));
						                                          emitKind   = format->kind;
						                                          s_emitFlag = "--emit";
				                                          } } });
				for (const char *flag : { "-o", "--output", "--emit-object" }) {
						addFlag({ .s_flag   = flag,
						          .s_help   = "Set the output file path.",
						          .v_action = CompilerFlag::Value{ .s_description = "a file path", .f_func = [this, flag] (const std::string_view path) {
								                                          p_outputPath.emplace(std::u8string(path.begin(), path.end()));
								                                          if (s_emitFlag.empty()) s_emitFlag = flag;
						                                          } } });
				}
		}

}
