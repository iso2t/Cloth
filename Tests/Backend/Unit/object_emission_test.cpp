// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <backend/backend.hpp>
#include <backend/checked_program_test_support.hpp>
#include <backend/lowered_module.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <future>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <diagnostics.hpp>
#include <lexer/lexer.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Object.h>
#include <llvm-c/Types.h>
#include <parser/parser.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>

namespace {

		using backend::test::checkProgram;
		using Code = cde::DiagnosticCode;

		TEST (BackendObjectEmission, IndependentCompilationsReturnOwnedObjectBytes) {
				const cloth::CheckedProgram         cp_first  = checkProgram("pub fn<int> main () = 42;");
				const cloth::CheckedProgram         cp_second = checkProgram("pub fn<int> main () = 7;");
				std::future<std::vector<std::byte>> f_first   = std::async(std::launch::async, [&] { return backend::emitObject(cp_first); });
				const std::vector<std::byte>        v_second  = backend::emitObject(cp_second);
				const std::vector<std::byte>        v_first   = f_first.get();
				ASSERT_FALSE(v_first.empty());
				ASSERT_FALSE(v_second.empty());
				EXPECT_NE(v_first, v_second);
		}

		template <typename Operation> void expectBackendError (Code code, std::string_view detail, Operation operation) {
				try {
						operation();
						FAIL() << "Expected a backend diagnostic";
				} catch (const cde::ClothDiagnostic &error) {
						EXPECT_EQ(error.getCode(), code) << error.what();
						EXPECT_NE(error.getMessage().find(detail), std::string::npos) << error.what();
				}
		}

		TEST (BackendObjectEmission, RejectsStructOffsetsAndSizesThatDisagreeWithCheckedFacts) {
				cloth::CheckedProgram cp_program = checkProgram(R"(typedef<struct> Inner { pub bool ready, pub int<12> value; }
typedef<struct> Sample { pub bool tagged, pub Inner inner; }
pub fn<int> main() { Sample sample := {true, {true, 42}}; return sample.inner.value -> int; })");
				ASSERT_EQ(cp_program.localTypes.size(), 1u);
				cloth::StructLayout &sl_outer   = cp_program.structLayouts.at(cp_program.localTypes.begin()->second);
				cloth::StructLayout &sl_inner   = cp_program.structLayouts.at(sl_outer.fields.at(1).type);
				std::uint64_t       &u64_offset = sl_inner.fieldOffsets.at(sl_inner.fields.at(1).symbol);
				u64_offset                      = 1;
				expectBackendError(Code::AbiLayout, "requires byte 1", [&] { static_cast<void>(backend::emitObject(cp_program)); });
				u64_offset            = 2;
				sl_outer.storage.size = 7;
				expectBackendError(Code::AbiLayout, "requires size 7", [&] { static_cast<void>(backend::emitObject(cp_program)); });
		}

		TEST (BackendObjectEmission, RejectsUnknownTargetsAndEmbeddedNulls) {
				const cloth::CheckedProgram cp_program = checkProgram("pub fn<int> main () = 42;");
				expectBackendError(Code::LlvmTarget, "cloth-unknown", [&] { static_cast<void>(backend::emitObject(cp_program, "cloth-unknown-none")); });
				const char s_triple[] = "x86_64-linux-gnu\0unused";
				expectBackendError(Code::LlvmTarget, "null byte",
				                   [&] { static_cast<void>(backend::emitObject(cp_program, std::string_view(s_triple, sizeof(s_triple) - 1))); });
		}

		TEST (BackendObjectEmission, ReportsVerifierFailures) {
				const backend::LoweredModule lm_module(checkProgram("pub fn<int> main () = 42;"));
				const LLVMValueRef           fn_main = LLVMGetNamedFunction(lm_module.get(), "main");
				LLVMInstructionEraseFromParent(LLVMGetBasicBlockTerminator(LLVMGetEntryBasicBlock(fn_main)));
				expectBackendError(Code::InvalidIr, "terminator", [&] { lm_module.verify(); });
				expectBackendError(Code::InvalidIr, "terminator", [&] { static_cast<void>(lm_module.emit(backend::EmitKind::LlvmIr)); });
		}

#if defined(__i386__) || defined(__x86_64__)
		void inspectObject (const std::vector<std::byte> &bytes, const auto &inspect) {
				ASSERT_FALSE(bytes.empty());
				const std::unique_ptr<LLVMOpaqueMemoryBuffer, decltype(&LLVMDisposeMemoryBuffer)> mb_buffer(
				    LLVMCreateMemoryBufferWithMemoryRange(reinterpret_cast<const char *>(bytes.data()), bytes.size(), "cloth", false), LLVMDisposeMemoryBuffer);
				char                                                                 *s_error = nullptr;
				const std::unique_ptr<LLVMOpaqueBinary, decltype(&LLVMDisposeBinary)> bin_object(LLVMCreateBinary(mb_buffer.get(), nullptr, &s_error),
				                                                                                 LLVMDisposeBinary);
				const std::unique_ptr<char, decltype(&LLVMDisposeMessage)>            msg_error(s_error, LLVMDisposeMessage);
				ASSERT_NE(bin_object, nullptr) << (msg_error ? msg_error.get() : "");
				inspect(bin_object.get());
		}

		void expectObject (const std::vector<std::byte> &bytes, LLVMBinaryType format, const char *entrySymbol) {
				inspectObject(bytes, [&] (LLVMBinaryRef object) {
						EXPECT_EQ(LLVMBinaryGetType(object), format);
						const std::unique_ptr<LLVMOpaqueSymbolIterator, decltype(&LLVMDisposeSymbolIterator)> it_symbol(LLVMObjectFileCopySymbolIterator(object),
						                                                                                                LLVMDisposeSymbolIterator);
						ASSERT_NE(it_symbol, nullptr);
						for (; !LLVMObjectFileIsSymbolIteratorAtEnd(object, it_symbol.get()); LLVMMoveToNextSymbol(it_symbol.get())) {
								const char *s_name = LLVMGetSymbolName(it_symbol.get());
								if (s_name && std::strcmp(s_name, entrySymbol) == 0) {
										const std::unique_ptr<LLVMOpaqueSectionIterator, decltype(&LLVMDisposeSectionIterator)> it_section(
										    LLVMObjectFileCopySectionIterator(object), LLVMDisposeSectionIterator);
										ASSERT_NE(it_section, nullptr);
										LLVMMoveToContainingSection(it_section.get(), it_symbol.get());
										EXPECT_FALSE(LLVMObjectFileIsSectionIteratorAtEnd(object, it_section.get()));
										return;
								}
						}
						FAIL() << "Missing entry symbol " << entrySymbol;
				});
		}

		TEST (BackendObjectEmission, NamedLibraryInterfaceSurvivesObjectEmission) {
				cloth::Lexer                lexer("pub fn<int> diff(int left, int right) = left - right;");
				const cloth::CheckedProgram program(cloth::SymbolTable(cloth::Parser(lexer).parse()), { .sizeBits = 64 }, {}, cloth::ProgramKind::Library,
				                                    { .name = "Arithmetic", .imports = {} });
				const std::pair<const char *, const char *> targets[] = { { "x86_64-w64-windows-gnu", ".clapi" },
						                                                      { "x86_64-unknown-linux-gnu", ".clapi" },
						                                                      { "x86_64-apple-darwin", "__clapi" } };
				for (const auto &[triple, section] : targets) {
						SCOPED_TRACE(triple);
						inspectObject(backend::emitObject(program, triple), [&] (LLVMBinaryRef object) {
								const std::unique_ptr<LLVMOpaqueSectionIterator, decltype(&LLVMDisposeSectionIterator)> sections(LLVMObjectFileCopySectionIterator(object),
								                                                                                                 LLVMDisposeSectionIterator);
								ASSERT_NE(sections, nullptr);
								for (; !LLVMObjectFileIsSectionIteratorAtEnd(object, sections.get()); LLVMMoveToNextSection(sections.get())) {
										const char *name = LLVMGetSectionName(sections.get());
										if (!name || std::strcmp(name, section) != 0) continue;
										const std::string_view contents(LLVMGetSectionContents(sections.get()), LLVMGetSectionSize(sections.get()));
										EXPECT_TRUE(contents.starts_with(std::string("cloth-interface-v1\n") + triple + "\nArithmetic\nArithmetic\tcloth_v1_"));
										return;
								}
								FAIL() << "Missing native interface section " << section;
						});
				}
		}

		struct TargetCase {
				const char         *triple;
				cloth::TargetLayout layout;
				LLVMBinaryType      format;
				const char         *symbol;
		};

		TEST (BackendObjectEmission, EmitsCoffAndElfForBothX86Widths) {
				const TargetCase v_targets[] = {
						{ .triple = "i686-w64-windows-gnu", .layout = { .sizeBits = 32, .scalar64Alignment32 = 8 }, .format = LLVMBinaryTypeCOFF, .symbol = "_main" },
						{ .triple = "x86_64-w64-windows-gnu", .layout = { .sizeBits = 64, .scalar64Alignment32 = 8 }, .format = LLVMBinaryTypeCOFF, .symbol = "main" },
						{ .triple = "i386-unknown-linux-gnu", .layout = { .sizeBits = 32, .scalar64Alignment32 = 4 }, .format = LLVMBinaryTypeELF32L, .symbol = "main" },
						{ .triple = "x86_64-unknown-linux-gnu", .layout = { .sizeBits = 64, .scalar64Alignment32 = 4 }, .format = LLVMBinaryTypeELF64L, .symbol = "main" }
				};
				for (const TargetCase &tc_target : v_targets) {
						SCOPED_TRACE(tc_target.triple);
						const cloth::CheckedProgram cp_program = checkProgram("pub fn<int> main() { int answer = 42; answer = 7; return answer; }", tc_target.layout);
						expectObject(backend::emitObject(cp_program, tc_target.triple), tc_target.format, tc_target.symbol);
#		if defined(_WIN32)
						if (tc_target.format == LLVMBinaryTypeCOFF) expectObject(backend::emitObject(cp_program), tc_target.format, tc_target.symbol);
#		elif defined(__linux__)
						if (tc_target.format != LLVMBinaryTypeCOFF) expectObject(backend::emitObject(cp_program), tc_target.format, tc_target.symbol);
#		endif
				}
		}

		TEST (BackendObjectEmission, RejectsPointerWidthAndIntegerAlignmentMismatches) {
				const cloth::CheckedProgram cp_program = checkProgram("pub fn<int> main () = 42;", { .sizeBits = 32, .scalar64Alignment32 = 4 });
				expectBackendError(Code::AbiLayout, "64-bit pointers", [&] { static_cast<void>(backend::emitObject(cp_program, "x86_64-unknown-linux-gnu")); });
				expectBackendError(Code::AbiLayout, "i64", [&] { static_cast<void>(backend::emitObject(cp_program, "i686-w64-windows-gnu")); });
		}
#endif

}
