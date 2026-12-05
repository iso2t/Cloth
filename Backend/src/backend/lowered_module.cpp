// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/driver/Objects.rst

#include <backend/backend.hpp>
#include <backend/lowered_module.hpp>
#include <backend/program_lowering.hpp>

#include <climits>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <diagnostics.hpp>
#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>

namespace backend {
		namespace {

				using Code          = cde::DiagnosticCode;
				using Message       = std::unique_ptr<char, decltype(&LLVMDisposeMessage)>;
				using TargetMachine = std::unique_ptr<LLVMOpaqueTargetMachine, decltype(&LLVMDisposeTargetMachine)>;
				using TargetData    = std::unique_ptr<LLVMOpaqueTargetData, decltype(&LLVMDisposeTargetData)>;
				using MemoryBuffer  = std::unique_ptr<LLVMOpaqueMemoryBuffer, decltype(&LLVMDisposeMemoryBuffer)>;

				void checkLLVMResult (LLVMBool failed, char *message, Code code, const char *operation) {
						const Message msg_detail(message, LLVMDisposeMessage);
						if (failed) {
								throw cde::ClothDiagnostic(code, msg_detail && *msg_detail ? std::format("{}\n{}", operation, msg_detail.get()) : std::string(operation));
						}
				}

				std::string normalizedTriple (const std::string &triple) {
						const Message normalized(LLVMNormalizeTargetTriple(triple.c_str()), LLVMDisposeMessage);
						return normalized.get();
				}
		}

		std::string toolchainTriple (unsigned sizeBits) {
				std::string s_triple(CLOTH_TOOLCHAIN_TRIPLE);
#if defined(__i386__) || defined(__x86_64__)
				// Only replace the architecture when switching widths. The vendor, OS, and ABI come from Cloth's toolchain.
				const unsigned u_archBits = s_triple.starts_with("x86_64") || s_triple.starts_with("amd64") ? 64u : 32u;
				if (sizeBits != u_archBits) s_triple.replace(0, s_triple.find('-'), sizeBits == 32 ? "i686" : "x86_64");
#else
				if (sizeBits != sizeof(void *) * CHAR_BIT) {
						throw cde::ClothDiagnostic(Code::UnsupportedTarget, std::format("The {} toolchain has no configured {}-bit target", s_triple, sizeBits));
				}
#endif
				return normalizedTriple(s_triple);
		}

		namespace {
				TargetMachine createTargetMachine (const std::string_view targetTriple, const unsigned sizeBits) {
						static const bool b_initialized = LLVMInitializeNativeTarget() == 0 && LLVMInitializeNativeAsmPrinter() == 0;
						if (!b_initialized) throw cde::ClothDiagnostic(Code::LlvmInitialization, "LLVM could not initialize the native target and assembly printer");

						if (targetTriple.find('\0') != std::string_view::npos) throw cde::ClothDiagnostic(Code::LlvmTarget, "A target triple contains a null byte");
						const std::string s_triple = targetTriple.empty() ? toolchainTriple(sizeBits) : normalizedTriple(std::string(targetTriple));
						LLVMTargetRef     t_target = nullptr;
						char             *s_error  = nullptr;
						const LLVMBool    b_failed = LLVMGetTargetFromTriple(s_triple.c_str(), &t_target, &s_error);
						checkLLVMResult(b_failed, s_error, Code::LlvmTarget, "LLVM target lookup failed");

						// References to constant data must also link into position-independent executables.
						TargetMachine tm_machine(LLVMCreateTargetMachine(t_target, s_triple.c_str(), "", "", LLVMCodeGenLevelNone, LLVMRelocPIC, LLVMCodeModelDefault),
						                         LLVMDisposeTargetMachine);
						if (!tm_machine) throw cde::ClothDiagnostic(Code::LlvmTarget, std::format("LLVM could not create a target machine for '{}'", s_triple));
						return tm_machine;
				}

				void configureModule (LLVMModuleRef module, LLVMTargetMachineRef machine, const cloth::TargetLayout &checkedLayout) {
						const Message    s_triple(LLVMGetTargetMachineTriple(machine), LLVMDisposeMessage);
						const TargetData td_layout(LLVMCreateTargetDataLayout(machine), LLVMDisposeTargetData);
						const unsigned   u_pointerBits = LLVMPointerSize(td_layout.get()) * CHAR_BIT;
						if (u_pointerBits != checkedLayout.sizeBits) {
								throw cde::ClothDiagnostic(Code::AbiLayout, std::format("Target '{}' uses {}-bit pointers. The program was checked for {}-bit pointers",
								                                                        s_triple.get(), u_pointerBits, checkedLayout.sizeBits));
						}
						// Check the native integer alignment classes and the stride of the widest Cloth integer.
						for (const unsigned u_width : { 8u, 16u, 32u, 64u, 128u, cloth::MAX_INTEGER_BITS }) {
								const LLVMTypeRef          ty_int = LLVMIntTypeInContext(LLVMGetModuleContext(module), u_width);
								const cloth::StorageLayout sl_actual{ .size      = LLVMABISizeOfType(td_layout.get(), ty_int),
										                                  .alignment = LLVMABIAlignmentOfType(td_layout.get(), ty_int) };
								if (const cloth::StorageLayout sl_expected = checkedLayout.integerStorage(u_width); sl_actual != sl_expected) {
										throw cde::ClothDiagnostic(
										    Code::AbiLayout, std::format("Target '{}' gives i{} size {} and alignment {}. The checked layout requires size {} and alignment {}",
										                                 s_triple.get(), u_width, sl_actual.size, sl_actual.alignment, sl_expected.size, sl_expected.alignment));
								}
						}
						LLVMSetTarget(module, s_triple.get());
						LLVMSetModuleDataLayout(module, td_layout.get());
				}

		}

		LoweredModule::LoweredModule (const cloth::CheckedProgram &program, std::string_view targetTriple, const CInputs &inputs) :
		    ctx_context(LLVMContextCreate(), LLVMContextDispose),
		    tm_machine(createTargetMachine(targetTriple, program.layout.sizeBits)),
		    mod_module(LLVMModuleCreateWithNameInContext("cloth", ctx_context.get()), LLVMDisposeModule) {
				configureModule(mod_module.get(), tm_machine.get(), program.layout);
				detail::lowerProgram(program, mod_module.get(), inputs);
		}

		LLVMModuleRef LoweredModule::get () const {
				return mod_module.get();
		}

		void LoweredModule::verify () const {
				char          *s_error  = nullptr;
				const LLVMBool b_failed = LLVMVerifyModule(get(), LLVMReturnStatusAction, &s_error);
				checkLLVMResult(b_failed, s_error, Code::InvalidIr, "LLVM module verification failed");
		}

		std::vector<std::byte> LoweredModule::emit (const EmitKind kind) const {
				verify();

				if (kind == EmitKind::LlvmIr) {
						const Message ir(LLVMPrintModuleToString(get()), LLVMDisposeMessage);
						if (!ir) throw cde::ClothDiagnostic(Code::LlvmEmission, "LLVM could not print the module");
						const auto bytes = std::as_bytes(std::span{ std::string_view(ir.get()) });
						return { bytes.begin(), bytes.end() };
				}

				const LLVMCodeGenFileType fileType  = kind == EmitKind::Assembly ? LLVMAssemblyFile : LLVMObjectFile;
				char                     *s_error   = nullptr;
				LLVMMemoryBufferRef       mb_output = nullptr;
				const LLVMBool            b_failed  = LLVMTargetMachineEmitToMemoryBuffer(tm_machine.get(), get(), fileType, &s_error, &mb_output);
				const MemoryBuffer        buffer(mb_output, LLVMDisposeMemoryBuffer);
				checkLLVMResult(b_failed, s_error, Code::LlvmEmission, "LLVM code emission failed");
				if (!buffer || LLVMGetBufferSize(buffer.get()) == 0) {
						throw cde::ClothDiagnostic(Code::LlvmEmission, "LLVM returned empty output");
				}
				const auto *p_bytes = reinterpret_cast<const std::byte *>(LLVMGetBufferStart(buffer.get()));
				return { p_bytes, p_bytes + LLVMGetBufferSize(buffer.get()) };
		}

		std::vector<std::byte> emit (const cloth::CheckedProgram &program, EmitKind kind, std::string_view targetTriple, const CInputs &inputs) {
				return LoweredModule(program, targetTriple, inputs).emit(kind);
		}

		std::vector<std::byte> emitObject (const cloth::CheckedProgram &program, std::string_view targetTriple) {
				return emit(program, EmitKind::Object, targetTriple);
		}

}
