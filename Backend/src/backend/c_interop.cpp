// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/driver/Objects.rst

#include <backend/c_interop.hpp>
#include <backend/clang_driver.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/scalar_lowering.hpp>

#include <algorithm>
#include <format>
#include <fstream>
#include <memory>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#ifdef _WIN32
#		include <random>
#else
#		include <cerrno>
#		include <cstdlib>
#		include <unistd.h> // mkdtemp on macOS
#endif

#include <cde/cloth_diagnostic.hpp>
#include <llvm-c/BitReader.h>
#include <llvm-c/Linker.h>
#include <semantic/checked_program.hpp>

namespace backend::detail {
		namespace fs = std::filesystem;
		using Code   = cde::DiagnosticCode;

		namespace {
				constexpr std::string_view bytePointer = "const __UINT8_TYPE__ *";

				std::string cAdapterName (std::size_t file, const cloth::Token &name) {
						const auto span = name.getSpan();
						return std::format("__cloth_c_binding_{}_{}_{}", file, span.startLine, span.startCol);
				}

				struct Scratch {
						fs::path directory;
						fs::path adapter;
						fs::path bitcode;

						Scratch () {
								const auto parent = fs::temp_directory_path();
#ifdef _WIN32
								unsigned nonce = std::random_device{}();
								do {
										directory = parent / std::format("cloth-c-{:08x}", nonce++);
								} while (!fs::create_directory(directory));
#else
								std::string pattern = (parent / "cloth-c-XXXXXX").native();
								if (!mkdtemp(pattern.data())) throw std::system_error(errno, std::generic_category(), pattern);
								directory = pattern;
#endif
								// Clang searches this directory first for quoted includes. Keep common
								// project filenames such as "adapter.c" available to the original source.
								adapter = directory / (directory.filename().string() + ".c");
								bitcode = directory / (directory.filename().string() + ".bc");
						}

						~Scratch () {
								std::error_code ignored;
								fs::remove(adapter, ignored);
								fs::remove(bitcode, ignored);
								fs::remove(directory, ignored);
						}
				};

				std::string cType (const cloth::ResolvedType &type) {
						if (type == cloth::ResolvedType(cloth::KBoolean)) return "_Bool";
						if (type == cloth::ResolvedType(cloth::KUsize)) return "__SIZE_TYPE__";
						if (type.floating()) return type.width == 32 ? "float" : "double";
						return std::format("__{}INT{}_TYPE__", type.unsignedInteger() ? "U" : "", type.width);
				}

				void lineDirective (std::ostream &out, const cloth::Token &token) {
						const auto span = token.getSpan();
						out << "#line " << span.startLine << " \"";
						for (const char ch : cloth::pathUtf8(span.source->getPath())) {
								switch (ch) {
										case '\\':
										case '"':
												out << '\\' << ch;
												break;
										case '\n':
												out << "\\n";
												break;
										case '\r':
												out << "\\r";
												break;
										default:
												out << ch;
								}
						}
						out << "\"\n";
				}

				void writeMappedSource (std::ostream &out, const cloth::Token &token, std::string_view text, std::size_t columnOffset = 0) {
						lineDirective(out, token);
						out << std::string(token.getSpan().startCol - 1 + columnOffset, ' ') << text << '\n';
				}

				void writeTargetTypeChecks (std::ostream &out, const cloth::CheckedProgram &program, std::span<const cloth::Symbol *const> bindings) {
						const auto writeIfUsed = [&] (const auto &matches, std::string_view assertion) {
								const auto first = std::ranges::find_if(bindings, [&] (const cloth::Symbol *symbol) {
										const auto &info = program.declarations.at(symbol);
										return std::ranges::any_of(info.parameters, matches) || std::ranges::any_of(info.returns, matches);
								});
								if (first != bindings.end()) writeMappedSource(out, (*first)->name, assertion);
						};
						writeIfUsed([] (const cloth::ResolvedType &type) { return type.floating() && type.width == 32; },
						            "_Static_assert(sizeof(float) * __CHAR_BIT__ == 32 && __FLT_RADIX__ == 2 && __FLT_MANT_DIG__ == 24 && "
						            "__FLT_MIN_EXP__ == -125 && __FLT_MAX_EXP__ == 128 && __FLT_HAS_DENORM__ == 1 && __FLT_HAS_INFINITY__ && "
						            "__FLT_HAS_QUIET_NAN__, \"Cloth float<32> requires a binary32 C float\");");
						writeIfUsed([] (const cloth::ResolvedType &type) { return type.floating() && type.width == 64; },
						            "_Static_assert(sizeof(double) * __CHAR_BIT__ == 64 && __FLT_RADIX__ == 2 && __DBL_MANT_DIG__ == 53 && "
						            "__DBL_MIN_EXP__ == -1021 && __DBL_MAX_EXP__ == 1024 && __DBL_HAS_DENORM__ == 1 && __DBL_HAS_INFINITY__ && "
						            "__DBL_HAS_QUIET_NAN__, \"Cloth float<64> requires a binary64 C double\");");
						writeIfUsed([] (const cloth::ResolvedType &type) { return type == cloth::ResolvedType(cloth::KUsize) || type.byteBuffer(); },
						            std::format("_Static_assert(sizeof(__SIZE_TYPE__) * __CHAR_BIT__ == {0}, \"Cloth usize requires a {0}-bit C size_t\");",
						                        program.layout.sizeBits));
						writeIfUsed([] (const cloth::ResolvedType &type) { return type.byteBuffer(); },
						            "_Static_assert(__CHAR_BIT__ == 8 && sizeof(__UINT8_TYPE__) == 1, \"Cloth byte buffers require 8-bit C bytes\");");
				}

				void writeInlineBody (std::ostream &out, const cloth::CallableSignature &signature, const cloth::DeclarationInfo &info, const cloth::Token &block,
				                      const std::string &adapter, std::string_view result, bool emit) {
						for (const auto &param : signature.parameters) {
								const auto &name = param.name.getLexeme();
								writeMappedSource(out, param.name, std::format("__cloth_c_parameter({0}, __is_identifier({0}));", name));
						}
						out << "#pragma clang diagnostic push\n#pragma clang diagnostic error \"-Wreturn-type\"\n";
						lineDirective(out, signature.getName());
						// Clang checks even unused definitions. Internal linkage lets it omit their code and external references.
						out << (emit ? "" : "static ") << result << ' ' << adapter << "(\n";
						if (info.parameters.empty()) out << "void";
						std::vector<std::pair<const cloth::Token *, std::string>> buffers;
						for (std::size_t i = 0; i < info.parameters.size(); ++i) {
								const auto &param = signature.parameters[i];
								const auto &name  = param.name.getLexeme();
								if (i) out << ", ";
								if (info.parameters[i].byteBuffer()) {
										std::string arg = "__cloth_bytes_" + std::to_string(i);
										while (std::ranges::any_of(signature.parameters,
										                           [&] (const auto &p) { return p.name.getLexeme() == arg || p.name.getLexeme() == arg + "_size"; }))
												arg += '_';
										out << bytePointer << arg << ", __SIZE_TYPE__ " << arg << "_size\n";
										buffers.emplace_back(&param.name, std::move(arg));
										continue;
								}
								out << (param.isMutable() ? "" : "const ") << cType(info.parameters[i]) << '\n';
								writeMappedSource(out, param.name, name);
						}
						if (buffers.empty()) {
								out << ")\n";
								writeMappedSource(out, block, block.getLexeme());
						} else {
								out << ") {\n";
								for (const auto &[name, arg] : buffers)
										writeMappedSource(out, *name, std::format("const struct __cloth_c_bytes {} = {{ {}, {}_size }};", name->getLexeme(), arg, arg));
								writeMappedSource(out, block, std::string_view(block.getLexeme()).substr(1), 1);
						}
						out << "#pragma clang diagnostic pop\n";
				}

				void writeBinding (std::ostream &out, const cloth::Symbol &symbol, const cloth::DeclarationInfo &info, const std::string &adapter, bool emit) {
						const auto *signature  = std::get<const cloth::CallableSignature *>(symbol.declaration);
						const auto &binding    = std::get<cloth::CInteropBody>(signature->executableBody()->value);
						const auto  symbolName = binding.symbolName();
						const auto  result     = info.returns.empty() ? "void" : cType(info.returns.front());
						if (!symbolName) return writeInlineBody(out, *signature, info, binding.implementation, adapter, result, emit);
						const auto  name = *symbolName;
						std::string types, parameters, arguments, emptyArguments, scalarParameters;
						const bool  hasBuffer = std::ranges::any_of(info.parameters, &cloth::ResolvedType::byteBuffer);
						for (std::size_t i = 0; i < info.parameters.size(); ++i) {
								std::string arg = "__cloth_arg_" + std::to_string(i);
								if (arg == name || arg + "_size" == name) arg += '_';
								const char *sep = i ? ", " : "";
								if (info.parameters[i].byteBuffer()) {
										types += std::format("{}{}, __SIZE_TYPE__", sep, bytePointer);
										parameters += std::format("{}{}{}, __SIZE_TYPE__ {}_size", sep, bytePointer, arg, arg);
										arguments += std::format("{}{}, {}_size", sep, arg, arg);
										emptyArguments += std::format("{}0, 0", sep);
								} else {
										const std::string type = cType(info.parameters[i]);
										types += sep + type;
										parameters += sep + type + " " + arg;
										arguments += sep + arg;
										if (hasBuffer) {
												emptyArguments += sep + arg;
												if (!scalarParameters.empty()) scalarParameters += ", ";
												scalarParameters += type + " " + arg;
										}
								}
						}
						if (types.empty()) parameters = types = "void";
						lineDirective(out, binding.implementation);
						// In C11, an old-style declaration f() is compatible with prototypes of
						// different arities. Requiring compatibility with exactly one rejects it.
						const std::string matches        = std::format("__builtin_types_compatible_p(__typeof__(&{}), {} (*)(", name, result);
						const char       *differentArity = info.parameters.empty() ? "int" : "void";
						out << "_Static_assert(" << matches << types << ")) && !" << matches << differentArity << ")), \"C signature mismatch for " << name
						    << ": a matching prototype is required\");\n";
						if (hasBuffer) {
								// const does not express non-retention. Clang can, however, check a declared nonnull requirement.
								out << "#pragma clang diagnostic push\n#pragma clang diagnostic error \"-Wnonnull\"\n";
								lineDirective(out, binding.implementation);
								out << "static inline __attribute__((unused)) void " << adapter << "_check_empty(" << (scalarParameters.empty() ? "void" : scalarParameters)
								    << ") { (void)(" << name << ")(" << emptyArguments << "); }\n";
								out << "#pragma clang diagnostic pop\n";
						}
						if (emit) {
								lineDirective(out, binding.implementation);
								out << result << " " << adapter << "(" << parameters << ") { " << (info.returns.empty() ? "" : "return ") << "(" << name << ")(" << arguments
								    << "); }\n";
						}
				}

				// LLVM's default diagnostic handler can terminate the process on a link error.
				// Keep the error on the normal driver path so partially linked output is discarded.
				struct LinkDiagnostics {
						LLVMContextRef        context;
						LLVMDiagnosticHandler previous;
						void                 *previousData;
						std::string           message;

						explicit LinkDiagnostics (LLVMContextRef ctx) :
						    context(ctx),
						    previous(LLVMContextGetDiagnosticHandler(ctx)),
						    previousData(LLVMContextGetDiagnosticContext(ctx)) {
								LLVMContextSetDiagnosticHandler(
								    ctx,
								    [] (LLVMDiagnosticInfoRef info, void *data) {
										    const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> text(LLVMGetDiagInfoDescription(info), LLVMDisposeMessage);
										    if (text) static_cast<LinkDiagnostics *>(data)->message += '\n' + std::string(text.get());
								    },
								    this);
						}

						~LinkDiagnostics () {
								LLVMContextSetDiagnosticHandler(context, previous, previousData);
						}
				};

				void mergeBitcode (const fs::path &path, LLVMModuleRef destination) {
						LLVMMemoryBufferRef buffer = nullptr;
						char               *error  = nullptr;
						if (LLVMCreateMemoryBufferWithContentsOfFile(cloth::pathUtf8(path).c_str(), &buffer, &error)) {
								const std::unique_ptr<char, decltype(&LLVMDisposeMessage)> message(error, LLVMDisposeMessage);
								throw cde::ClothDiagnostic(Code::CInteropToolchain, std::string("Cannot read Clang bitcode: ") + message.get());
						}
						const std::unique_ptr<LLVMOpaqueMemoryBuffer, decltype(&LLVMDisposeMemoryBuffer)> ownedBuffer(buffer, LLVMDisposeMemoryBuffer);
						const auto                                                                        context = LLVMGetModuleContext(destination);
						LinkDiagnostics                                                                   diagnostics(context);
						LLVMModuleRef                                                                     source = nullptr;
						if (LLVMParseBitcodeInContext2(context, buffer, &source))
								throw cde::ClothDiagnostic(Code::CInteropToolchain, "Cannot decode Clang bitcode" + diagnostics.message, {},
								                           "Use CLOTH_CLANG to select Clang from the same LLVM release as Cloth");
						std::unique_ptr<LLVMOpaqueModule, decltype(&LLVMDisposeModule)> owned(source, LLVMDisposeModule);
						if (std::string_view(LLVMGetTarget(source)) != LLVMGetTarget(destination) ||
						    std::string_view(LLVMGetDataLayoutStr(source)) != LLVMGetDataLayoutStr(destination))
								throw cde::ClothDiagnostic(Code::CInteropToolchain,
								                           std::format("Clang target '{}' ({}) differs from Cloth target '{}' ({})", LLVMGetTarget(source),
								                                       LLVMGetDataLayoutStr(source), LLVMGetTarget(destination), LLVMGetDataLayoutStr(destination)));
						if (LLVMLinkModules2(destination, owned.release()))
								throw cde::ClothDiagnostic(Code::CInteropToolchain, "Could not link C bitcode into the Cloth module" + diagnostics.message);
				}

				void emitAdapterCall (const ModuleFunctions &functions, const cloth::Symbol &symbol, LLVMValueRef wrapper, LLVMValueRef adapter) {
						const auto &info        = functions.program.declarations.at(&symbol);
						const auto  abiType     = LLVMGlobalGetValueType(adapter);
						const auto  clothResult = LLVMGetReturnType(LLVMGlobalGetValueType(wrapper));
						const auto  unsupported = [&] {
                return cde::ClothDiagnostic(Code::CInteropToolchain,
								                             "Unsupported C ABI for '" + symbol.name.getLexeme() + "' on " + LLVMGetTarget(functions.module),
								                             { { .span = symbol.name.getSpan(), .text = "C interop signature" } });
						};
						const auto bufferCount = std::ranges::count_if(info.parameters, &cloth::ResolvedType::byteBuffer);
						if (LLVMIsFunctionVarArg(abiType) || LLVMCountParams(adapter) != info.parameters.size() + bufferCount ||
						    (LLVMGetTypeKind(LLVMGetReturnType(abiType)) == LLVMVoidTypeKind) != info.returns.empty())
								throw unsupported();

						const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> builder(LLVMCreateBuilderInContext(LLVMGetModuleContext(functions.module)),
						                                                                                LLVMDisposeBuilder);
						const auto                                                              block = LLVMGetEntryBasicBlock(wrapper);
						LLVMInstructionEraseFromParent(LLVMGetBasicBlockTerminator(block));
						LLVMPositionBuilderAtEnd(builder.get(), block);
						ScalarLowering scalars(functions.module, builder.get(), functions.program.layout);
						const auto     convert = [&] (LLVMValueRef value, const cloth::ResolvedType &type, LLVMTypeRef destination) {
                const auto source = LLVMTypeOf(value);
                if (type == cloth::ResolvedType(cloth::KBoolean) && LLVMGetTypeKind(source) == LLVMIntegerTypeKind &&
                    LLVMGetTypeKind(destination) == LLVMIntegerTypeKind) {
                    const auto bit = LLVMGetIntTypeWidth(source) == 1 ? value : scalars.predicate(value);
                    return LLVMBuildZExtOrBitCast(builder.get(), bit, destination, "");
                }
                if (source != destination) throw unsupported();
                return value;
						};
						std::vector<LLVMValueRef> arguments;
						const auto                append = [&] (LLVMValueRef value, const cloth::ResolvedType &type) {
                arguments.push_back(convert(value, type, LLVMTypeOf(LLVMGetParam(adapter, static_cast<unsigned>(arguments.size())))));
						};
						for (unsigned i = 0; i < info.parameters.size(); ++i) {
								const auto &type  = info.parameters[i];
								const auto  value = LLVMGetParam(wrapper, i);
								if (type.byteBuffer()) {
										// The caller owns the argument snapshot. Export only its initialized bytes.
										const auto cells = growable_array::elements(builder.get(), value);
										append(LLVMBuildSelect(builder.get(), LLVMBuildIsNull(builder.get(), cells.length, ""), LLVMConstNull(LLVMTypeOf(cells.data)), cells.data,
										                       ""),
										       type);
										append(cells.length, cloth::ResolvedType(cloth::KUsize));
								} else
										append(value, type);
						}
						const auto call = LLVMBuildCall2(builder.get(), abiType, adapter, arguments.data(), static_cast<unsigned>(arguments.size()), "");
						LLVMSetInstructionCallConv(call, LLVMGetFunctionCallConv(adapter));
						// The target C ABI can require attributes such as zeroext on both sides of the call.
						// Index zero describes the result and parameter indices start at one.
						for (unsigned index = LLVMAttributeReturnIndex; index <= arguments.size(); ++index) {
								std::vector<LLVMAttributeRef> attributes(LLVMGetAttributeCountAtIndex(adapter, index));
								if (attributes.empty()) continue;
								LLVMGetAttributesAtIndex(adapter, index, attributes.data());
								for (const auto attribute : attributes) LLVMAddCallSiteAttribute(call, index, attribute);
						}
						if (info.returns.empty())
								LLVMBuildRetVoid(builder.get());
						else
								LLVMBuildRet(builder.get(), convert(call, info.returns.front(), clothResult));
				}
		}

		void compileCInterop (const cloth::CheckedProgram &program, const CInputs &inputs, const std::string &triple, const ModuleFunctions *functions) {
				if (program.cInteropUnits.empty() && inputs.sources.empty()) return;
				const auto            module = functions ? functions->module : nullptr;
				Scratch               scratch;
				std::vector<fs::path> options{ "--target=" + triple, "-x", "c", "-std=gnu11" };
				if (triple.find("windows") == std::string::npos) options.emplace_back("-fPIC");
				for (const auto &directory : inputs.includeDirectories) {
						options.emplace_back("-I");
						options.push_back(fs::absolute(directory));
				}
				if (module) {
						options.insert(options.end(), { "-emit-llvm", "-c", "-o", scratch.bitcode });
				} else
						options.emplace_back("-fsyntax-only");
				const auto compile = [&] (const fs::path &input, const fs::path &quotedDirectory = {}) {
						auto args = options;
						if (!quotedDirectory.empty()) args.insert(args.end(), { "-iquote", quotedDirectory });
						args.push_back(input);
						runClang(args);
						if (module) mergeBitcode(scratch.bitcode, module);
				};
				for (const auto &[file, symbols] : program.cInteropUnits) {
						const auto   &unit = program.units.at(file)->getSourceUnit();
						std::ofstream out;
						out.exceptions(std::ios::failbit | std::ios::badbit);
						out.open(scratch.adapter, std::ios::binary);
						// Define the view before a vendor header can introduce macros named data or size.
						if (std::ranges::any_of(symbols, [&] (const auto *symbol) {
								    return std::ranges::any_of(program.declarations.at(symbol).parameters, &cloth::ResolvedType::byteBuffer);
						    }))
								out << "struct __cloth_c_bytes { const __UINT8_TYPE__ *data; __SIZE_TYPE__ size; };\n";
						// Compare the written and preprocessed parameter name. A function-like macro such as min can still be used as a bare name.
						out << "#define __cloth_c_spelling(...) #__VA_ARGS__\n"
						       "#define __cloth_c_parameter(p, valid) _Static_assert((valid) && !__builtin_strcmp(#p, __cloth_c_spelling(p)), "
						       "\"C interop parameter '\" #p \"' must be a C identifier unchanged by macro expansion\")\n";
						if (const auto &preamble = unit.cPreamble) {
								const std::string_view braces = preamble->getLexeme();
								writeMappedSource(out, *preamble, braces.substr(1, braces.size() - 2), 1);
						}
						writeTargetTypeChecks(out, program, symbols);
						std::vector<std::pair<const cloth::Symbol *, LLVMValueRef>> adapters;
						for (const auto *symbol : symbols) {
								const auto wrapper = functions ? functions->findDefinedFunction(*symbol) : nullptr;
								writeBinding(out, *symbol, program.declarations.at(symbol), cAdapterName(file, symbol->name), wrapper != nullptr);
								if (wrapper) adapters.emplace_back(symbol, wrapper);
						}
						out.close();
						compile(scratch.adapter, fs::absolute(unit.getSource()->getPath()).parent_path());
						for (const auto &[symbol, wrapper] : adapters) {
								const auto name     = cAdapterName(file, symbol->name);
								const auto function = LLVMGetNamedFunction(module, name.c_str());
								if (!function || LLVMIsDeclaration(function)) throw cde::ClothDiagnostic(Code::CInteropToolchain, "Missing generated C adapter '" + name + "'");
								emitAdapterCall(*functions, *symbol, wrapper, function);
								LLVMSetLinkage(function, LLVMInternalLinkage);
						}
				}
				for (const auto &source : inputs.sources) compile(fs::absolute(source));
		}
}

void backend::checkCInterop (const cloth::CheckedProgram &program, const CInputs &inputs) {
		if (!program.cInteropUnits.empty() || !inputs.sources.empty()) detail::compileCInterop(program, inputs, toolchainTriple(program.layout.sizeBits), nullptr);
}
