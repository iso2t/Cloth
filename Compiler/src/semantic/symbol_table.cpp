// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/function_declaration.hpp>
#include <ast/decl/interface_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/source_unit.hpp>
#include <diagnostics.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth {
	namespace {

		bool allowsOverloads (SymbolKind kind) {
			return kind == SymbolKind::Function || kind == SymbolKind::Method || kind == SymbolKind::Operator || kind == SymbolKind::Constructor ||
			       kind == SymbolKind::StateMethodContract;
		}

		Symbol &declare (SymbolScope &scope, SymbolKind kind, const Token &name, const std::optional<Token> &visibility, SymbolDeclaration declaration,
		                 const PublicBlockOrigin &publicBlock = {}) {
			std::vector<Symbol> &v_symbols = scope[name.getNameKey()];
			const auto           previous  = std::ranges::find_if(v_symbols, [kind] (const Symbol &entry) {
				return entry.kind == SymbolKind::Namespace || kind == SymbolKind::Constant || entry.kind == SymbolKind::Constant ||
				       (entry.kind == kind && !allowsOverloads(kind));
			});
			if (previous != v_symbols.end()) throw cde::DeclarationErrors::duplicate(previous->name, name);
			Symbol &symbol =
			    v_symbols.emplace_back(kind, visibility || publicBlock ? Visibility::Public : Visibility::Private, name, declaration, SymbolScope{});
			if (!visibility) symbol.publicBlock = publicBlock;
			return symbol;
		}

		void collectCallable (SymbolScope &scope, SymbolKind kind, const CallableSignature &callable, const PublicBlockOrigin &publicBlock = {}) {
			declare(scope, kind, callable.getName(), callable.visibility, &callable, publicBlock);
		}

		void collectConstant (SymbolScope &scope, const ConstantDeclaration &constant, const PublicBlockOrigin &publicBlock) {
			declare(scope, SymbolKind::Constant, constant.name, constant.visibility, &constant, publicBlock);
		}

		void collectMethod (SymbolScope &scope, const MethodDeclaration &method, const PublicBlockOrigin &publicBlock = {}) {
			collectCallable(scope, method.operatorMember ? SymbolKind::Operator : SymbolKind::Method, method, publicBlock);
		}

		void collectStateMembers (SymbolScope &scope, const StateBodyDeclaration &state) {
			for (const StateMemberPtr &smp_member : state.members) {
				if (const auto *md_method = dynamic_cast<const MethodDeclaration *>(smp_member.get())) {
					collectMethod(scope, *md_method);
				} else {
					const auto &sid_initializer = dynamic_cast<const StateInitializerDeclaration &>(*smp_member);
					declare(scope, SymbolKind::StateInitializer, sid_initializer.keyword, sid_initializer.visibility, &sid_initializer);
				}
			}
		}

		void collectClassState (SymbolScope &scope, const StateClassMember &member, const PublicBlockOrigin &publicBlock) {
			if (const auto *nsd_state = dynamic_cast<const NestedStateDeclaration *>(&member)) {
				Symbol &sym_state = declare(scope, SymbolKind::State, nsd_state->name, nsd_state->visibility, nsd_state, publicBlock);
				collectStateMembers(sym_state.members, *nsd_state);
			} else if (const auto *sad_attachment = dynamic_cast<const StateAttachmentDeclaration *>(&member)) {
				declare(scope, SymbolKind::StateAttachment, sad_attachment->name, sad_attachment->visibility, sad_attachment, publicBlock);
			} else {
				collectCallable(scope, SymbolKind::StateMethodContract, dynamic_cast<const StateMethodContractDeclaration &>(member), publicBlock);
			}
		}

		void collectClassMembers (SymbolScope &scope, const ClassDeclaration &type) {
			std::size_t st_fieldIndex = 0;
			for (const ClassParameterDeclaration &cpd_parameter : type.parameters) {
				Symbol &sym_field =
				    declare(scope, SymbolKind::Field, cpd_parameter.parameter.name, cpd_parameter.visibility, &cpd_parameter, cpd_parameter.publicBlock);
				sym_field.classFieldIndex = st_fieldIndex++;
			}
			for (const ClassMember &cm_member : type.members) {
				if (const ClassFieldDeclaration *cfd_field = std::get_if<ClassFieldDeclaration>(&cm_member.value)) {
					Symbol &sym_field         = declare(scope, SymbolKind::Field, cfd_field->name, cfd_field->visibility, cfd_field, cm_member.publicBlock);
					sym_field.classFieldIndex = st_fieldIndex++;
				} else if (const MethodDeclaration *md_method = std::get_if<MethodDeclaration>(&cm_member.value)) {
					collectMethod(scope, *md_method, cm_member.publicBlock);
				} else if (const auto *constant = std::get_if<ConstantDeclaration>(&cm_member.value)) {
					collectConstant(scope, *constant, cm_member.publicBlock);
				} else if (const auto *function = std::get_if<FunctionDeclaration>(&cm_member.value)) {
					collectCallable(scope, SymbolKind::Function, *function, cm_member.publicBlock);
				} else if (const ConstructorDeclaration *cd_constructor = std::get_if<ConstructorDeclaration>(&cm_member.value)) {
					collectCallable(scope, SymbolKind::Constructor, *cd_constructor, cm_member.publicBlock);
				} else if (const DestructorDeclaration *dd_destructor = std::get_if<DestructorDeclaration>(&cm_member.value)) {
					const Token &t_tilde = dd_destructor->getOperator();
					const Token &t_type  = dd_destructor->name;
					const Token  t_name(t_tilde.getLexeme() + t_type.getLexeme(), TokenType::Identifier,
					                    TokenSpan::spanThrough(t_tilde.getSpan(), t_type.getSpan()));
					declare(scope, SymbolKind::Destructor, t_name, dd_destructor->visibility, dd_destructor, cm_member.publicBlock);
				} else {
					collectClassState(scope, *std::get<StateClassMemberPtr>(cm_member.value), cm_member.publicBlock);
				}
			}
		}

	}

	SymbolTable::SymbolTable (SourceUnit source) : su_source(std::move(source)) {
		collectDeclarations(ss_globals, su_source.declarations);
	}

	const Symbol *SymbolTable::findNamespace (std::string_view name) const {
		const auto it = ss_globals.find(name);
		if (it == ss_globals.end() || it->second.front().kind != SymbolKind::Namespace) return nullptr;
		return &it->second.front();
	}

	void SymbolTable::collectDeclarations (SymbolScope &scope, const std::vector<DeclarationPtr> &declarations) {
		for (const DeclarationPtr &dp_declaration : declarations) {
			if (const auto *block = dynamic_cast<const NamespaceDeclaration *>(dp_declaration.get())) {
				SymbolScope *members = &scope;
				for (const Token &name : block->path) {
					auto &group = (*members)[name.getNameKey()];
					if (group.empty()) group.emplace_back(SymbolKind::Namespace, Visibility::Public, name, block, SymbolScope{});
					if (group.front().kind != SymbolKind::Namespace) throw cde::DeclarationErrors::duplicate(group.front().name, name);
					members = &group.front().members;
				}
				collectDeclarations(*members, block->declarations);
			} else if (const auto *fd_function = dynamic_cast<const FunctionDeclaration *>(dp_declaration.get())) {
				collectCallable(scope, SymbolKind::Function, *fd_function, fd_function->publicBlock);
			} else if (const auto *constant = dynamic_cast<const ConstantDeclaration *>(dp_declaration.get())) {
				collectConstant(scope, *constant, constant->publicBlock);
			} else if (const TypeDeclarationPtr tdp_type = std::dynamic_pointer_cast<const TypeDeclaration>(dp_declaration)) {
				collectType(scope, tdp_type);
			} else {
				const auto &tsd_state = dynamic_cast<const TopLevelStateDeclaration &>(*dp_declaration);
				Symbol     &sym_state = declare(scope, SymbolKind::State, tsd_state.name, tsd_state.visibility, &tsd_state, tsd_state.publicBlock);
				collectStateMembers(sym_state.members, tsd_state);
				for (const TypeDeclarationPtr &tdp_nested : tsd_state.nestedTypes) {
					collectType(sym_state.members, tdp_nested);
				}
			}
		}
	}

	void SymbolTable::visitFileDeclarations (const std::function<void(const Symbol &)> &visit) const {
		const auto walk = [&] (auto &self, const SymbolScope &scope) -> void {
			for (const auto &[name, symbols] : scope)
				for (const auto &symbol : symbols) {
					if (symbol.kind == SymbolKind::Namespace)
						self(self, symbol.members);
					else
						visit(symbol);
				}
		};
		walk(walk, ss_globals);
	}

	void SymbolTable::collectType (SymbolScope &scope, const TypeDeclarationPtr &type) {
		SymbolScope &ss_members = declare(scope, SymbolKind::Type, type->name, type->visibility, type.get(), type->publicBlock).members;
		if (const std::shared_ptr<const ClassDeclaration> cdp_class = std::dynamic_pointer_cast<const ClassDeclaration>(type)) {
			const PrimaryConstructorDeclaration &pcd_primary = *v_primaryConstructors.emplace_back(std::make_shared<PrimaryConstructorDeclaration>(cdp_class));
			collectCallable(ss_members, SymbolKind::Constructor, pcd_primary, pcd_primary.publicBlock);
			collectClassMembers(ss_members, *cdp_class);
		} else if (const auto *sd_struct = dynamic_cast<const StructDeclaration *>(type.get())) {
			for (const StructFieldDeclaration &sfd_field : sd_struct->fields) {
				declare(ss_members, SymbolKind::Field, sfd_field.name, sfd_field.visibility, &sfd_field, sfd_field.publicBlock);
			}
			for (const MethodDeclaration &md_method : sd_struct->methods) {
				collectMethod(ss_members, md_method, md_method.publicBlock);
			}
			for (const FunctionDeclaration &function : sd_struct->functions) collectCallable(ss_members, SymbolKind::Function, function, function.publicBlock);
			for (const ConstantDeclaration &constant : sd_struct->constants) collectConstant(ss_members, constant, constant.publicBlock);
		} else if (const auto *intrinsic = dynamic_cast<const IntrinsicTypeDeclaration *>(type.get())) {
			for (const MethodDeclaration &method : intrinsic->methods) collectMethod(ss_members, method);
		} else if (const auto *ed_enum = dynamic_cast<const EnumDeclaration *>(type.get())) {
			for (const EnumFieldDeclaration &efd_field : ed_enum->fields) {
				declare(ss_members, SymbolKind::Field, efd_field.name, efd_field.visibility, &efd_field, efd_field.publicBlock);
			}
			for (std::size_t st_index = 0; st_index < ed_enum->cases.size(); ++st_index) {
				const EnumCaseDeclaration &ecd_case = ed_enum->cases[st_index];
				Symbol &sym_case         = declare(ss_members, SymbolKind::EnumCase, ecd_case.name, ecd_case.visibility, &ecd_case, ecd_case.publicBlock);
				sym_case.enumCaseOrdinal = st_index;
			}
			for (const MethodDeclaration &md_method : ed_enum->methods) {
				collectMethod(ss_members, md_method, md_method.publicBlock);
			}
			for (const FunctionDeclaration &function : ed_enum->functions) collectCallable(ss_members, SymbolKind::Function, function, function.publicBlock);
		} else {
			const auto &id_interface = dynamic_cast<const InterfaceDeclaration &>(*type);
			for (const InterfaceMethodDeclaration &imd_method : id_interface.methods) {
				collectCallable(ss_members, SymbolKind::Method, imd_method, imd_method.publicBlock);
			}
		}
		for (const TypeDeclarationPtr &tdp_nested : type->nestedTypes) {
			collectType(ss_members, tdp_nested);
		}
	}

}
