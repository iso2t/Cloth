// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/storage/Aggregates.rst

#include <backend/growable_array.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/runtime.hpp>
#include <backend/value_types.hpp>

#include <cloth/array.h>
#include <cstddef>
#include <initializer_list>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/Types.h>
#include <semantic/resolved_type.hpp>

namespace backend::detail::rectangular_array {

	cloth::ResolvedType leafType (cloth::ResolvedType type) {
		while (cloth::semantic::hasArrayShape(type)) {
			if (type.nullable()) type.suffixes.pop_back();
			type.suffixes.pop_back();
		}
		return type;
	}

	cloth::ResolvedType openType (cloth::ResolvedType type) {
		const auto leaf = leafType(type);
		for (std::size_t i = leaf.suffixes.size(); i < type.suffixes.size(); ++i)
			if (std::holds_alternative<cloth::ArraySuffix>(type.suffixes[i])) type.suffixes[i] = cloth::ArraySuffix{};
		return type;
	}

	bool supported (const cloth::ResolvedType &type) {
		if (!type.array() || !cloth::semantic::hasArrayShape(type.element())) return false;
		auto row  = type;
		bool open = false;
		while (cloth::semantic::hasArrayShape(row)) {
			if (row.nullable()) row.suffixes.pop_back();
			open |= !row.arrayExtent().has_value();
			row.suffixes.pop_back();
		}
		row.suffixes.emplace_back(cloth::ArraySuffix{});
		return open && growable_array::supported(row);
	}

	LLVMValueRef shape (LLVMTypeRef descriptor, cloth::ResolvedType array) {
		LLVMValueRef              value = LLVMConstNull(descriptor);
		const LLVMTypeRef         word  = LLVMStructGetTypeAtIndex(descriptor, 1);
		std::vector<LLVMValueRef> fields(LLVMCountStructElementTypes(descriptor));
		for (unsigned i = 0; i < fields.size(); ++i) fields[i] = LLVMGetAggregateElement(value, i);
		if (const auto count = array.arrayExtent()) fields[1] = LLVMConstInt(word, *count, false);
		for (unsigned i = 2; cloth::semantic::hasArrayShape(array = array.element()); ++i) {
			if (array.nullable()) array = array.element();
			if (const auto count = array.arrayExtent()) {
				const LLVMTypeRef extent    = LLVMStructGetTypeAtIndex(descriptor, i);
				LLVMValueRef      members[] = { LLVMConstInt(word, *count, false), LLVMConstAllOnes(LLVMStructGetTypeAtIndex(extent, 1)) };
				fields[i]                   = LLVMConstNamedStruct(extent, members, 2);
			}
		}
		return LLVMConstNamedStruct(descriptor, fields.data(), static_cast<unsigned>(fields.size()));
	}

	void call (LLVMBuilderRef builder, LLVMModuleRef module, const char *name, std::initializer_list<LLVMValueRef> arguments, LLVMValueRef layout) {
		std::vector<LLVMValueRef> inputs(arguments);
		inputs.push_back(layout);
		callRuntime(builder, module, name, LLVMVoidTypeInContext(LLVMGetModuleContext(module)), std::move(inputs));
	}
}

namespace backend::detail {
	LLVMValueRef ValueTypes::rowLayout (const cloth::ResolvedType &type) {
		const auto open = rectangular_array::openType(type);
		if (const auto found = m_rowLayouts.find(open); found != m_rowLayouts.end()) return found->second;
		std::vector<char> dimensions;
		auto              leaf = open;
		while (leaf.array()) {
			leaf              = leaf.element();
			const bool tagged = leaf.nullable() && cloth::semantic::hasArrayShape(leaf);
			dimensions.push_back(tagged ? ClothRowTagged : 0);
			if (tagged) leaf = leaf.element();
		}
		bool shared = false;
		for (char &dimension : std::views::reverse(dimensions)) {
			shared |= dimension == ClothRowTagged;
			if (shared) dimension |= ClothRowSharedShape;
		}
		const LLVMContextRef context    = LLVMGetModuleContext(mod_module);
		const LLVMTypeRef    pointer    = LLVMPointerTypeInContext(context, 0);
		const LLVMTypeRef    word       = LLVMIntPtrTypeInContext(context, LLVMGetModuleDataLayout(mod_module));
		const auto           cell       = cellLayout(leaf);
		const LLVMValueRef   operations = cellOperations(leaf);
		const auto           constant   = [&] (LLVMValueRef value, const char *name) {
			const LLVMValueRef global = LLVMAddGlobal(mod_module, LLVMTypeOf(value), name);
			LLVMSetLinkage(global, LLVMPrivateLinkage);
			LLVMSetGlobalConstant(global, true);
			LLVMSetUnnamedAddress(global, LLVMGlobalUnnamedAddr);
			LLVMSetInitializer(global, value);
			return global;
		};
		const LLVMValueRef levels =
		    shared ? constant(LLVMConstStringInContext(context, dimensions.data(), static_cast<unsigned>(dimensions.size()), true), "cloth.row.dimensions") :
		             LLVMConstNull(pointer);
		LLVMValueRef fields[] = { LLVMConstInt(word, dimensions.size(), false), LLVMConstInt(word, cell.size, false), LLVMConstInt(word, cell.alignment, false),
		                          operations ? operations : LLVMConstNull(pointer), levels };
		const LLVMValueRef layout = constant(LLVMConstStructInContext(context, fields, 5, false), "cloth.row.layout");
		m_rowLayouts.emplace(open, layout);
		return layout;
	}
}
