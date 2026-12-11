// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <unordered_map>

#include <llvm-c/Types.h>

namespace cloth {
	struct Expression;
	struct ResolvedType;
	struct Symbol;
	struct TokenSpan;
}

namespace backend::detail {
	struct ModuleFunctions;

	class EnumPayloads {
	public:
		struct Read {
			LLVMValueRef value;
			bool         owned;
		};

		explicit EnumPayloads (ModuleFunctions &functions);
		Read read (LLVMBuilderRef builder, const cloth::Symbol &field, LLVMValueRef tag, const cloth::TokenSpan &use);

	private:
		struct Table {
			LLVMValueRef data;
			LLVMTypeRef  initializerType;
		};

		Table        table (const cloth::Symbol &field, const cloth::TokenSpan &use);
		LLVMValueRef constant (const cloth::Expression &value, const cloth::ResolvedType &destination);

		ModuleFunctions                                 &mf_functions;
		std::unordered_map<const cloth::Symbol *, Table> m_tables;
	};
}
