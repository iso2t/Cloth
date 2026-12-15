// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/internals/Frontend.rst

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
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
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/type/type_parameters.hpp>
#include <ast/type/type_reference.hpp>
#include <diagnostics.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/native_module.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

namespace cloth {

	bool ExpressionInfo::suppliesHeapCell (const Expression &expression) const {
		return (consumedOwner && !types.empty()) || (heapResult && heapResult->heapReturn) || dynamic_cast<const HeapAllocationExpression *>(&expression);
	}

	const AddressableStorage *ExpressionInfo::referenceStorage (const ResolvedType &target, const bool writable) const {
		if (!storage || (writable && !storage->writable) || resultKind() != ResultKind::Single || storage->type != target) return nullptr;
		return &*storage;
	}

	std::vector<StorageRegion> ExpressionInfo::slotRegions () const {
		auto regions = borrow.regions;
		if (storage && storage->pointerSlotRegion) regions.back() = *storage->pointerSlotRegion;
		return regions;
	}

	PointerBorrow AddressableStorage::addressBorrow (std::vector<StorageRegion> slotRegions) const {
		slotRegions.push_back(region);
		return { .regions = std::move(slotRegions), .target = target };
	}

	const ResolvedType &DeclarationInfo::requireValueType () const {
		if (!value) throw std::logic_error("Declaration has no resolved value type");
		return *value;
	}

	std::optional<std::size_t> DeclarationInfo::borrowResultArgument (std::span<const std::size_t> parameterForArgument) const {
		auto source = borrowResultSource;
		while (source) {
			const auto argument = std::ranges::find(parameterForArgument, *source);
			if (argument != parameterForArgument.end()) return static_cast<std::size_t>(argument - parameterForArgument.begin());
			const auto earlier = pointerDefaultSources.find(*source);
			if (earlier == pointerDefaultSources.end()) break;
			source = earlier->second;
		}
		return {};
	}

	std::optional<ResolvedType> ExpressionInfo::representedAt (const std::size_t slot) const {
		if (slot < representedResults.size()) return representedResults[slot];
		return slot == 0 ? representedType : std::nullopt;
	}

	std::optional<bool> ExpressionInfo::integerTruth () const {
		const IntegerConstant *ic_value = std::get_if<IntegerConstant>(&numericConstant);
		if (!ic_value) return std::nullopt;
		return std::ranges::any_of(ic_value->magnitude, [] (const std::uint32_t word) { return word != 0; });
	}

	ResultKind ExpressionInfo::resultKind () const {
		if (!fallsThrough) return ResultKind::Never;
		if (types.empty()) return ResultKind::Empty;
		return types.size() == 1 ? ResultKind::Single : ResultKind::Multiple;
	}

	ExpressionInfo ExpressionInfo::never () {
		return { .types = {}, .fallsThrough = false };
	}

	const ProviderSelection *BodyFacts::providerFor (const Expression &expression) const {
		const auto entry = providers.find(&expression);
		return entry == providers.end() ? nullptr : &entry->second;
	}

	bool BodyFacts::isDirectReceiver (const Expression &expression) const {
		const Expression *e_root = &expression;
		while (const auto *ce_cast = dynamic_cast<const CastExpression *>(e_root)) {
			// A conversion operator can return a different instance. A state transition has no result.
			if (const auto it_cast = expressions.find(ce_cast);
			    it_cast == expressions.end() || it_cast->second.argumentContract || it_cast->second.types.empty())
				return false;
			e_root = ce_cast->operand.get();
		}
		const auto *ne_name = dynamic_cast<const NameExpression *>(e_root);
		return ne_name && ne_name->name.getLexeme() == toString(KSelf);
	}

	const MethodRef *TypeDispatch::methodTarget (const CallDispatch &call) const {
		if (call.kind == DispatchKind::Interface) {
			const ResolvedType &view = call.receiver.classReference() ? call.contract.owner : call.receiver;
			for (const InterfaceTarget &target : interfaceTargets)
				if (target.view == view && target.contract == call.contract) return &target.implementation;
		} else if (call.kind == DispatchKind::Virtual) {
			for (const MethodSlot &slot : methods)
				if (slot.contract == call.contract && slot.implementation) return &slot.implementation.value();
		}
		return nullptr;
	}

	const StateMethod *TypeDispatch::stateTarget (const MethodRef &contract) const {
		for (const StateMethod &method : stateMethods)
			if (method.contract == contract) return &method;
		return nullptr;
	}

	const StateMethod *CheckedProgram::stateTarget (const TypeDispatch &table, const CallDispatch &call) const {
		if (const auto *method = table.stateTarget(call.contract)) return method;
		if (!numberConstraintState || !isNumber(call.receiver)) return nullptr;
		// A public Constrained attachment binds the Number contract to the host's own state method slot.
		for (const StateMethod &method : table.stateMethods) {
			for (const auto &[selection, body] : method.implementations) {
				if (body.symbol == call.contract.symbol && stateIdentity(selection) == numberConstraintState) return &method;
			}
		}
		return nullptr;
	}

	const GenericInstance *CheckedProgram::typeInstance (const ResolvedType &type) const {
		if (!type.declaration || type.arguments().empty()) return nullptr;
		return &instances.at({ .declaration = type.declaration, .receiver = std::nullopt, .arguments = type.arguments() });
	}

	bool CheckedProgram::supportsConstant (const ResolvedType &type) const {
		if (type.dependent() || type.nullable()) return false;
		if (const auto *endpoint = rangeEndpoint(type)) return endpoint->integer() || endpoint->floating();
		return type.primitiveFamily().has_value() || type.enumeration();
	}

	const ResolvedType *CheckedProgram::rangeEndpoint (const ResolvedType &type) const {
		if (!rangeStruct || type.declaration != rangeStruct || type.arguments().size() != 1) return nullptr;
		if (!type.suffixes.empty() && !(type.suffixes.size() == 1 && type.nullable())) return nullptr;
		return &type.arguments().front();
	}

	CheckedProgram::CheckedProgram (SymbolTable entry, const TargetLayout layout, std::filesystem::path standardLibraryRoot, const ProgramKind kind,
	                                const NativeModules &modules) :
	    layout(layout),
	    standardLibraryRoot(std::move(standardLibraryRoot)),
	    kind(kind),
	    recordExternInterfaces(modules.recordExternInterfaces) {
		if (layout.sizeBits != 32 && layout.sizeBits != 64) throw std::invalid_argument("A Cloth target requires a 32- or 64-bit size type");
		if (layout.scalar64Alignment32 != 4 && layout.scalar64Alignment32 != 8) throw std::invalid_argument("Invalid 32-bit target scalar alignment");
		units.emplace_back(std::make_unique<SymbolTable>(std::move(entry)));
		semantic::Analyzer(*this).check(modules);
	}

	std::vector<const Expression *> CheckedProgram::enumFieldValues (const Symbol &field) const {
		const Symbol &sym_owner = *declarations.at(&field).owner;
		const auto   &ed_enum   = static_cast<const EnumDeclaration &>(*std::get<const TypeDeclaration *>(sym_owner.declaration));
		// Field symbols point into this declaration's field vector. Checked case values use the same order.
		const auto                      st_column = static_cast<std::size_t>(std::get<const EnumFieldDeclaration *>(field.declaration) - ed_enum.fields.data());
		std::vector<const Expression *> v_values(ed_enum.cases.size());
		for (const auto &val : sym_owner.members | std::views::values) {
			for (const Symbol &member : val) {
				if (member.kind == SymbolKind::EnumCase) v_values.at(member.enumCaseOrdinal) = enumPayloads.at(&member).at(st_column);
			}
		}
		return v_values;
	}
}

namespace cloth::semantic {

	void fail (const Code code, const TokenSpan &span, std::string message, const Token *related) {
		std::vector<cde::SourceLabel> v_labels{ { .span = span, .text = message } };
		if (related) {
			v_labels.push_back({ .span = related->getSpan(), .text = "declared here" });
		}
		throw cde::ClothDiagnostic(code, std::move(message), std::move(v_labels));
	}

	const CallableSignature *callable (const Symbol &symbol) {
		const CallableSignature *const *cs_value = std::get_if<const CallableSignature *>(&symbol.declaration);
		return cs_value ? *cs_value : nullptr;
	}

	const TypeParameterList *typeParameters (const Symbol &symbol) {
		const std::optional<TypeParameterList> *opt_parameters = nullptr;
		if (const CallableSignature *cs_callable = callable(symbol)) {
			if (const auto *fn = dynamic_cast<const FunctionDeclaration *>(cs_callable)) {
				opt_parameters = &fn->typeParameters;
			} else if (const auto *mt = dynamic_cast<const MethodDeclaration *>(cs_callable)) {
				opt_parameters = &mt->typeParameters;
			} else if (const auto *mt = dynamic_cast<const InterfaceMethodDeclaration *>(cs_callable)) {
				opt_parameters = &mt->typeParameters;
			} else if (const auto *mt = dynamic_cast<const StateMethodContractDeclaration *>(cs_callable)) {
				opt_parameters = &mt->typeParameters;
			}
		} else if (symbol.kind == SymbolKind::Type) {
			const auto *const td_type = std::get<const TypeDeclaration *>(symbol.declaration);
			if (const auto *cd_class = dynamic_cast<const ClassDeclaration *>(td_type)) {
				opt_parameters = &cd_class->typeParameters;
			} else if (const auto *sd_struct = dynamic_cast<const StructDeclaration *>(td_type)) {
				opt_parameters = &sd_struct->typeParameters;
			} else if (const auto *id_interface = dynamic_cast<const InterfaceDeclaration *>(td_type)) {
				opt_parameters = &id_interface->typeParameters;
			}
		}
		return opt_parameters && *opt_parameters ? &**opt_parameters : nullptr;
	}

	Analyzer::Analyzer (CheckedProgram &program) : program(program) {
	}

	void Analyzer::check (const NativeModules &modules) {
		program.declarations.emplace(&objectRoot(), DeclarationInfo{ .file = 0, .owner = nullptr });
		loadImports(modules);
		resolveSignatures();
		checkBodies();
		checkWidthAnnotations();
		checkFormatterDefaults();
		checkInstances();
		checkFormatterDefaults();
		checkInstantiatedBounds();
		publishDispatch();
		resolveHeapReturns();
		checkHeapCalls(program);
		for (const auto &[key, instance] : program.instances) checkHeapCalls(instance.body);
		for (const auto &[host, facts] : program.attachmentBodies) checkHeapCalls(facts);
		checkLifetimes();
		program.entryPoint = entryPoint();
	}

	void Analyzer::resolveSignatures () {
		b_hasReferenceDeclarations = std::ranges::any_of(v_order, [] (const Symbol *symbol) { return asClass(symbol) || asInterface(symbol); });
		registerIntrinsics();
		for (const Symbol *sym : v_order) checkParameterNames(*sym);
		for (const Symbol *sym : v_order) declarations.pending.try_emplace(sym);
		for (const Symbol *sym : v_order) {
			const DeclarationInfo &signature = declarations.at(sym);
			if (signature.intrinsic) checkIntrinsicSignature(*sym, *signature.intrinsic);
		}
		checkDeclarations();
	}

	DeclarationInfo &Analyzer::DeclarationResolver::at (const Symbol *symbol) {
		DeclarationInfo &info = analyzer.program.declarations.at(symbol);
		const auto       it   = pending.find(symbol);
		if (it == pending.end()) return info;
		if (it->second.error) std::rethrow_exception(it->second.error);
		if (it->second.resolving)
			fail(Code::ConstantCycle, symbol->name.getSpan(),
			     "Cyclic dependency on the signature of '" + symbol->name.getLexeme() + "' in a constant initializer");
		it->second.resolving = true;
		try {
			analyzer.resolveDeclaration(*symbol);
			if (symbol->kind == SymbolKind::Function) {
				const FunctionBody *body  = callable(*symbol)->executableBody();
				info.acceptsHeapArguments = body && (std::holds_alternative<BlockBody>(body->value) || std::holds_alternative<ExpressionBody>(body->value));
			}
		} catch (...) {
			// Overload probes can catch a diagnostic and try another candidate.
			it->second.error = std::current_exception();
			throw;
		}
		pending.erase(it);
		return info;
	}

	void Analyzer::checkInstantiatedBounds () {
		// Expand dependencies first so recursively growing bounds retain their template-limit diagnostic.
		for (const Symbol *sym_declaration : v_order) {
			if (const TypeParameterList *tpl_parameters = typeParameters(*sym_declaration))
				for (const TypeParameterDeclaration &tp_parameter : tpl_parameters->parameters)
					for (const TypeParameterBound &tp_bound : tp_parameter.bounds)
						if (const TypeReference *tr_bound = std::get_if<TypeReference>(&tp_bound.value))
							checkBounds(type(*tr_bound, *sym_declaration), tr_bound->getSpan(), *sym_declaration);
		}
	}

	Candidates Analyzer::lookup (const Symbol &context, const std::string &name, std::optional<SymbolKind> kind, bool includePrelude) const {
		for (const Symbol *sym = &context; sym; sym = program.declarations.at(sym).owner) {
			Candidates v_found;
			if (sym->kind == SymbolKind::Type && (!kind || *kind == SymbolKind::Type) && sym->name.getNameKey() == name) {
				v_found.push_back(sym);
			}
			if (const auto it_members = sym->members.find(name); it_members != sym->members.end()) {
				for (const Symbol &member : it_members->second) {
					if (!kind || member.kind == *kind) v_found.push_back(&member);
				}
			}
			if (!v_found.empty()) {
				return v_found;
			}
		}
		Candidates v_found = lookupFile(context, name, includePrelude);
		if (kind) std::erase_if(v_found, [&] (const Symbol *symbol) { return symbol->kind != *kind; });
		return v_found;
	}

	const Symbol *Analyzer::lookupTypeRoot (const Symbol &context, const std::string &name, bool qualified) const {
		if (const Candidates v_types = lookup(context, name, SymbolKind::Type); !v_types.empty()) return v_types.front();
		// A top-level state can own the first nested type in a dotted path.
		return qualified ? lookupFileState(context, name) : nullptr;
	}

	bool Analyzer::hasTypeName (const Symbol &context, const Token &name, bool qualified) const {
		return genericParameter(context, name.getNameKey()) || lookupTypeRoot(context, name.getNameKey(), qualified);
	}

	bool Analyzer::hasExplicitTypeName (const Symbol &context, const Token &name) const {
		return genericParameter(context, name.getNameKey()) || !lookup(context, name.getNameKey(), SymbolKind::Type, /*includePrelude=*/false).empty();
	}

	const Symbol *Analyzer::lookupFileState (const Symbol &context, const std::string &name) const {
		for (const Symbol *sym_candidate : lookupFile(context, name))
			if (sym_candidate->kind == SymbolKind::State) return sym_candidate;
		return nullptr;
	}

	Candidates Analyzer::lookupFile (const Symbol &context, const std::string &name, bool includePrelude) const {
		const auto &info = program.declarations.at(&context);
		for (const Symbol *space = info.enclosingNamespace; space; space = program.declarations.at(space).enclosingNamespace) {
			if (auto found = namespaceScope(*space, info.file).find(name); !found.empty()) return found;
		}
		const Names &names = v_names[info.file];
		const auto   it    = names.find(name);
		Candidates   v_found;
		if (it != names.end() && (includePrelude || !it->second.fromPrelude)) v_found = it->second.symbols;
		if (name == objectRoot().name.getNameKey()) v_found.push_back(&objectRoot());
		return v_found;
	}

	const Symbol *Analyzer::inaccessibleDeclaration (const Symbol &symbol, const Symbol &context) const {
		for (const Symbol *item = &symbol; item; item = program.declarations.at(item).owner) {
			// A primary constructor uses the class's scope, including file-private and private nested classes.
			if (item->visibility == Visibility::Public ||
			    (item->kind == SymbolKind::Constructor && dynamic_cast<const PrimaryConstructorDeclaration *>(callable(*item)))) {
				continue;
			}
			const DeclarationInfo &decl = program.declarations.at(item);
			if (!decl.owner) {
				return decl.file == program.declarations.at(&context).file ? nullptr : item;
			}
			const Symbol *scope = &context;
			while (scope && scope != decl.owner) {
				scope = program.declarations.at(scope).owner;
			}
			if (!scope) {
				return item;
			}
		}
		return nullptr;
	}

	bool Analyzer::accessible (const Symbol &symbol, const Symbol &context) const {
		return !inaccessibleDeclaration(symbol, context);
	}

	bool Analyzer::accessible (const Candidate &candidate, const Symbol &context) const {
		if (candidate.viaGenericEquality) return candidate.symbol->visibility == Visibility::Public;
		if (!candidate.dispatch || candidate.dispatch->kind != DispatchKind::State) return accessible(*candidate.symbol, context);
		const Symbol &sym_host = *candidate.dispatch->contract.owner.declaration;
		if (!accessible(sym_host, context)) return false;
		if (candidate.symbol->visibility == Visibility::Public || accessible(*candidate.symbol, context)) return true;
		for (const Symbol *sym_scope = &context; sym_scope; sym_scope = program.declarations.at(sym_scope).owner) {
			if (sym_scope == &sym_host) return true;
		}
		return false;
	}

	void Analyzer::requireAccess (const Symbol &symbol, const Symbol &context, const TokenSpan &use) const {
		const Symbol *hidden = inaccessibleDeclaration(symbol, context);
		if (!hidden) return;
		if (hidden->kind == SymbolKind::Constructor) {
			throw cde::ClothDiagnostic(Code::PrivateClassMember, "Constructor of '" + hidden->name.getLexeme() + "' is private",
			                           { { .span = use, .text = "private constructor used here" },
			                             { .span = hidden->name.getSpan(), .text = "private constructor declared here" } },
			                           "Mark this constructor 'pub' to allow construction from outside the class.");
		}
		fail(hidden->kind == SymbolKind::Type ? Code::PrivateNestedType : Code::PrivateClassMember, use, "'" + hidden->name.getLexeme() + "' is private",
		     &hidden->name);
	}

	void Analyzer::checkBodies () {
		collectFormatterClasses();
		for (const Symbol *sym_declaration : v_order) collectSignature(*sym_declaration);
		// Bind every body before typing any of them. Functions and methods each follow file and source order.
		Candidates v_bodies = v_order;
		std::ranges::stable_sort(v_bodies, {}, [&] (const Symbol *symbol) {
			const TokenSpan ts_name = symbol->name.getSpan();
			const unsigned  u_group = symbol->kind == SymbolKind::Function                                         ? 0u :
			                          (symbol->kind == SymbolKind::Method || symbol->kind == SymbolKind::Operator) ? 1u :
			                                                                                                         2u;
			return std::tuple{ u_group, declarations.at(symbol).file, ts_name.startLine, ts_name.startCol };
		});
		for (const Symbol *sym : v_bodies) {
			if (const auto it_hosts = m_stateHosts.find(standaloneState(*sym)); it_hosts == m_stateHosts.end()) {
				BodyChecker(*this, *sym, program, {}, declarations.at(sym)).resolveDeclarationNames();
			} else {
				for (const ResolvedType &rt_host : it_hosts->second)
					BodyChecker(*this, *sym, program, {}, declarations.at(sym), &rt_host).resolveDeclarationNames();
			}
		}
		for (const Symbol *sym : v_bodies) {
			if (sym->classFieldIndex) {
				continue;
			}
			if (const TypeDeclaration *const *type = std::get_if<const TypeDeclaration *>(&sym->declaration)) {
				if (const auto *enumeration = dynamic_cast<const EnumDeclaration *>(*type)) {
					for (const EnumFieldDeclaration &field : enumeration->fields)
						checkBodyOf(*std::ranges::find(sym->members.at(field.name.getNameKey()), SymbolKind::Field, &Symbol::kind));
					for (const EnumCaseDeclaration &entry : enumeration->cases)
						checkBodyOf(*std::ranges::find(sym->members.at(entry.name.getNameKey()), SymbolKind::EnumCase, &Symbol::kind));
				}
			}
			const Symbol *sym_primary = declarations.at(sym).primaryConstructor;
			if (sym_primary) {
				checkBodyOf(*sym_primary);
			}
			checkBodyOf(*sym);
			if (!sym_primary) {
				continue;
			}
			const auto &cd_class = static_cast<const ClassDeclaration &>(*std::get<const TypeDeclaration *>(sym->declaration));
			// The primary checked its defaults and the class checked its base call. Field initializers now follow source order.
			for (const ClassMember &cm_member : cd_class.members) {
				if (const ClassFieldDeclaration *cfd_field = std::get_if<ClassFieldDeclaration>(&cm_member.value)) {
					const std::vector<Symbol> &v_group = sym->members.at(cfd_field->name.getNameKey());
					checkBodyOf(*std::ranges::find(v_group, SymbolKind::Field, &Symbol::kind));
				}
			}
		}
	}

	const Symbol *Analyzer::standaloneState (const Symbol &member) const {
		const Symbol *sym_state = declarations.at(&member).owner;
		return sym_state && sym_state->kind == SymbolKind::State && !declarations.at(sym_state).owner ? sym_state : nullptr;
	}

	const BodyFacts &Analyzer::openBody (const ResolvedType *attachment) const {
		return attachment ? program.attachmentBodies.at(ownerType(*attachment->declaration)) : static_cast<const BodyFacts &>(program);
	}

	void Analyzer::checkAttachedBody (const Symbol &member, const ResolvedType &host, BodyFacts &facts, const Substitutions &arguments,
	                                  DeclarationInfo &signature) {
		const ResolvedType *rt_previous = std::exchange(rt_activeAttachment, &host);
		try {
			BodyChecker(*this, member, facts, arguments, signature, &host).check();
		} catch (...) {
			rt_activeAttachment = rt_previous;
			throw;
		}
		rt_activeAttachment = rt_previous;
	}

	void Analyzer::checkBodyOf (const Symbol &symbol) {
		if (s_checked.contains(&symbol)) {
			return;
		}
		if (!s_checking.insert(&symbol).second) {
			fail(Code::InvalidOperatorDeclaration, symbol.name.getSpan(), "Recursive operator needs an explicit result type");
		}
		try {
			const auto it_hosts = m_stateHosts.find(standaloneState(symbol));
			if (const TypeReference *tr_width = widthSelector(symbol)) {
				if (isTemplate(symbol)) widthTemplate(symbol, tr_width->getName().getLexeme() == toString(KInteger) ? MAX_INTEGER_BITS : 64u);
			} else if (it_hosts != m_stateHosts.end()) {
				for (const ResolvedType &rt_host : it_hosts->second)
					checkAttachedBody(symbol, rt_host, program.attachmentBodies[rt_host], {}, declarations.at(&symbol));
			} else {
				BodyChecker(*this, symbol, program, {}, declarations.at(&symbol)).check();
			}
			if (symbol.kind == SymbolKind::Operator) checkPublicSurface(symbol);
		} catch (const cde::ClothDiagnostic &) {
			s_checking.erase(&symbol);
			checkFormatterDefaults();
			throw;
		} catch (...) {
			s_checking.erase(&symbol);
			throw;
		}
		s_checking.erase(&symbol);
		s_checked.insert(&symbol);
	}

	const ConstantValue &Analyzer::constantValue (const Symbol &symbol, const Token &use) {
		if (s_checking.contains(&symbol))
			fail(Code::ConstantCycle, use.getSpan(), "Cyclic initializer for constant '" + symbol.name.getLexeme() + "'", &symbol.name);
		checkBodyOf(symbol);
		return program.constants.at(&symbol);
	}

	const ResultTypes &Analyzer::resultsOf (const Symbol &symbol) {
		if (declarations.at(&symbol).inferResult) {
			checkBodyOf(symbol);
		}
		return declarations.at(&symbol).returns;
	}

	const DeclarationInfo &Analyzer::borrowResultContract (const Symbol &symbol, const TokenSpan &span) {
		const DeclarationInfo &info = declarations.at(&symbol);
		if (info.returns.size() != 1 || !info.returns.front().borrowDepth())
			fail(Code::PointerLifetime, span, "An inferred result has no declared borrow contract", &symbol.name);
		if (s_checking.contains(&symbol)) fail(Code::PointerLifetime, span, "Cannot infer a borrowed result through a recursive call", &symbol.name);
		checkBodyOf(symbol);
		return info;
	}

	ResultTypes Analyzer::callResults (const Symbol &symbol, const Substitutions &arguments, unsigned operatorWidth) {
		if (operatorWidth) return widthSignature(symbol, arguments, operatorWidth).returns;
		ResultTypes results;
		for (const ResolvedType &type : resultsOf(symbol)) results.push_back(substitute(type, arguments));
		return results;
	}
}
