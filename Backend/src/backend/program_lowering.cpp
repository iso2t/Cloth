// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Backend.rst

#include <backend/backend.hpp>
#include <backend/c_interop.hpp>
#include <backend/dispatch.hpp>
#include <backend/function_abi.hpp>
#include <backend/lowering/function_lowering.hpp>
#include <backend/program_lowering.hpp>

#include <cstddef>
#include <memory>

#include <diagnostics.hpp>
#include <llvm-c/Core.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>

namespace backend::detail {

		void lowerProgram (const cloth::CheckedProgram &program, LLVMModuleRef module, const CInputs &inputs) {
				if (!program.entryPoint && !program.nativeModules.contains(0)) {
						throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidCompilationRequest, "LLVM lowering requires a checked executable or a named library");
				}
				const LLVMContextRef                                                    ctx_context = LLVMGetModuleContext(module);
				ModuleFunctions                                                         mf_functions(program, module);
				const std::unique_ptr<LLVMOpaqueBuilder, decltype(&LLVMDisposeBuilder)> ir_builder(LLVMCreateBuilderInContext(ctx_context), LLVMDisposeBuilder);
				if (program.nativeModules.contains(0) || program.recordExternInterfaces) mf_functions.recordInterfaces();
				if (program.entryPoint)
						mf_functions.emitNativeEntry(ir_builder.get(), mf_functions.declareFunction(*program.entryPoint));
				else
						mf_functions.declareExports();
				std::size_t st_index = 0;
				do {
						for (; st_index < mf_functions.pending.size(); ++st_index) {
								// Copy the work item before lowering can append a callee or a recursive default.
								const FunctionBodyToEmit body = mf_functions.pending[st_index];
								LLVMPositionBuilderAtEnd(ir_builder.get(), LLVMAppendBasicBlockInContext(ctx_context, body.function, "entry"));
								FunctionLowering fl_function(mf_functions, ir_builder.get(), body);
								fl_function.lowerFunction(body);
						}
						mf_functions.dispatch.resolve(mf_functions);
				} while (st_index < mf_functions.pending.size());
				mf_functions.dispatch.finish();
				// Only Cloth entry points own a text-indexing scope. Wrap their returns after C bodies have been filled in.
				const auto entries = mf_functions.textIndexingEntries();
				compileCInterop(program, inputs, LLVMGetTarget(module), &mf_functions);
				mf_functions.scopeTextIndexing(ir_builder.get(), entries);
		}

}
