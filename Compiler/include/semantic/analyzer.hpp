// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>

namespace cloth {
	struct BindingDeclaration;
	struct ParsedArrayExtent;
	struct ParsedArraySuffix;
}

namespace cloth::semantic {

	inline constexpr std::string_view NUMERIC_MODULE     = "std/numeric.co";
	inline constexpr std::string_view RANGE_MODULE       = "std/range.co";
	inline constexpr std::string_view PRIMITIVE_MODULE   = "std/primitive.co";
	inline constexpr std::string_view PRELUDE_MODULE     = "std/prelude.co";
	inline constexpr std::string_view CONSOLE_MODULE     = "std/console.co";
	inline constexpr std::string_view COLLECTIONS_MODULE = "std/collections.co";

	struct GenericLimit {
		Code        code;
		std::string message;
	};

	struct GenericDependency {
		TokenSpan        use;
		std::string_view name;
	};

	[[noreturn]] void failGenericLimit (const GenericLimit &limit, const Token &declaration, const TokenSpan &use,
	                                    const std::vector<GenericDependency> &ancestry);

	std::optional<GenericLimit> genericLimit (unsigned nesting, std::size_t depth, std::size_t count, bool symbolic);

	struct FileNameBinding;
	using Names = std::map<std::string, FileNameBinding, std::less<>>;

	struct QualifiedScope {
		const Token       *qualifier;
		const SymbolScope *exports;
		bool               includePrivate = false;
		const Names       *reexports      = nullptr;

		[[nodiscard]] Candidates                    find (const std::string &key) const;
		[[nodiscard]] Candidates                    members (const Token &name) const;
		[[nodiscard]] const Symbol                 *typeRoot (const Token &name, bool nested) const;
		[[nodiscard]] std::optional<QualifiedScope> nested (const Token &name) const;
	};

	struct FileNameBinding {
		Candidates                    symbols;
		bool                          fromPrelude = false;
		std::optional<QualifiedScope> module      = {};
	};

	enum class MemberLookup { Declaration, CallContract };

	class Analyzer {
	public:
		explicit Analyzer (CheckedProgram &program);
		const ConstantValue                                 &constantValue (const Symbol &symbol, const Token &use);
		void                                                 check (const NativeModules &modules);
		CheckedProgram                                      &program;

		// Reading a signature may first require typing a named constant or one of its dependencies.
		struct DeclarationResolver {
			struct Pending {
				bool               resolving = false;
				std::exception_ptr error     = {};
			};

			Analyzer                         &analyzer;
			std::map<const Symbol *, Pending> pending = {};

			DeclarationInfo &at (const Symbol *symbol);
			IntegerValue     arrayExtentMagnitude (const ParsedArrayExtent &extent, const Symbol &context) const;
		};

		mutable DeclarationResolver declarations{ *this };
		// Named storage that can be reached through a local pointer or reference in a body.
		std::set<const Token *> borrowedLocals;
		[[nodiscard]] bool      consoleOverload (const Symbol &symbol) const;
		[[nodiscard]] const Symbol *formatRenderer (const Symbol &symbol) const;

		[[nodiscard]] const Symbol            *indexValidator (const Symbol &operation) const;
		void                                   resolveOperator (const Symbol &operation);
		[[nodiscard]] bool                     hasOperator (std::string_view name) const;
		void                                   checkCollectionOperator (const Symbol &operation) const;
		[[nodiscard]] std::optional<Iteration> snapshotLayout (const ResolvedType &type) const;
		void                                   useArrayLiteral (const ResolvedType &type, const ArrayLiteral &literal);

		[[nodiscard]] ResolvedType type (const TypeReference &reference, const Symbol &context, unsigned depth = 0, bool allowOpen = false) const;
		[[nodiscard]] ResolvedType checkedType (const TypeReference &reference, const Symbol &context, const Substitutions &arguments = {},
		                                        bool allowOpen = false, unsigned operatorWidth = 0) const;
		[[nodiscard]] ResolvedType substitute (ResolvedType type, const Substitutions &arguments) const;
		void                       applyArguments (ResolvedType &type, ResultTypes arguments) const;
		[[nodiscard]] const TypeParameterDeclaration *genericParameter (const Symbol &context, const std::string &name) const;
		[[nodiscard]] bool                            hasTypeName (const Symbol &context, const Token &name, bool qualified = false) const;
		[[nodiscard]] bool                            hasExplicitTypeName (const Symbol &context, const Token &name) const;
		[[nodiscard]] ResolvedType                    ownerType (const Symbol &symbol) const;
		[[nodiscard]] ResolvedType                    selfType (const Symbol &context, const TokenSpan &span) const;
		[[nodiscard]] Substitutions                   argumentsOf (const ResolvedType &type) const;
		[[nodiscard]] Candidates lookup (const Symbol &context, const std::string &name, std::optional<SymbolKind> kind = {}, bool includePrelude = true) const;
		[[nodiscard]] const Symbol                 *lookupTypeRoot (const Symbol &context, const std::string &name, bool qualified) const;
		[[nodiscard]] const Symbol                 *lookupFileState (const Symbol &context, const std::string &name) const;
		[[nodiscard]] Candidates                    lookupFile (const Symbol &context, const std::string &name, bool includePrelude = true) const;
		[[nodiscard]] std::optional<QualifiedScope> lookupScope (const Symbol &context, const std::vector<Token> &path) const;
		[[nodiscard]] std::vector<Candidate>        members (const ResolvedType &type, std::string_view name, SymbolKind kind,
		                                                     MemberLookup lookup = MemberLookup::Declaration) const;
		[[nodiscard]] const Symbol                 *primitiveOwner (const ResolvedType &type) const;
		[[nodiscard]] bool                          accessible (const Symbol &symbol, const Symbol &context) const;
		void                                        requireAccess (const Symbol &symbol, const Symbol &context, const TokenSpan &use) const;
		[[nodiscard]] bool                          accepts (const ResolvedType &expected, const ResolvedType &actual) const;

		[[nodiscard]] bool hasReferenceDeclarations () const {
			return b_hasReferenceDeclarations;
		}

		[[nodiscard]] bool                           numeric (const ResolvedType &type) const;
		[[nodiscard]] ResolvedType                   boundShape (const ResolvedType &type) const;
		[[nodiscard]] const NumericWidthBound       *widthBound (const TypeParameterDeclaration &parameter) const;
		[[nodiscard]] ResultTypes                    typeBounds (const ResolvedType &parameter) const;
		[[nodiscard]] ResultTypes                    applicationsOf (const ResolvedType &actual, const Symbol &definition) const;
		[[nodiscard]] bool                           fieldEqualityMayCall (const ResolvedType &type, const Token &operation) const;
		[[nodiscard]] OperatorSelection              derivedEquality (const ResolvedType &type, const Symbol &context, const TokenSpan &where);
		[[nodiscard]] bool                           satisfiesEqualityBound (ResolvedType type, const Token &operation, const Symbol &context) const;
		[[nodiscard]] bool                           classEqualityMayCall (const ResolvedType &type, Operator operation = OEqual) const;
		[[nodiscard]] std::vector<ReferenceEquality> referenceEquality (const ResolvedType &type, Operator operation) const;
		[[nodiscard]] bool                           moreSpecificOperator (const ResolvedType &left, const ResolvedType &right, const ResolvedType &otherLeft,
		                                                                   const ResolvedType &otherRight) const;
		[[nodiscard]] bool       anyReceiverClass (const ResolvedType &type, const std::function<bool(const ResolvedType &)> &matches) const;
		std::optional<MethodRef> formatterFor (const ResolvedType &type) const;
		void                     checkFormatterDefault (const ResolvedType &element, const TokenSpan &receiver, const Token &parameter, bool record);
		bool                     checkDefaultExpression (const std::function<bool()> &check);
		[[nodiscard]] bool       mayBeAbsent (const ResolvedType &type) const;
		[[nodiscard]] bool       hasMultipleTypeBounds (const ResolvedType &type) const;
		[[nodiscard]] bool       referenceType (const ResolvedType &type) const;
		void                     checkBounds (const ResolvedType &type, const TokenSpan &where, const Symbol &use) const;
		void checkBounds (const TypeParameterDeclaration &parameter, const Substitutions &arguments, const Symbol &use, const TokenSpan &where) const;

		struct LifetimeBody {
			struct Receiver {
				// Attached state bodies use the attaching type for state operations on self.
				ResolvedType  type;
				const Symbol *state = nullptr;
			};

			const Symbol           *context;
			BodyFacts              *facts;
			std::optional<Receiver> receiver;
		};

		void                   recordLifetimeBody (LifetimeBody body, bool initializationMayCall);
		[[nodiscard]] bool     preservesNewReceiver (const ResolvedType &host, const Symbol &constructor) const;
		const ResultTypes     &resultsOf (const Symbol &symbol);
		const DeclarationInfo &borrowResultContract (const Symbol &symbol, const TokenSpan &span);
		void                   recordHeapReturn (DeclarationInfo &signature, const Expression &site, const ExpressionInfo &value);
		void                   recordHeapBinding (BodyFacts &facts, const BindingDeclaration &binding, const DeclarationInfo &producer);
		ResultTypes            callResults (const Symbol &symbol, const Substitutions &arguments, unsigned operatorWidth);
		DeclarationInfo        widthSignature (const Symbol &symbol, const Substitutions &arguments, unsigned width);
		const BodyFacts       &widthTemplate (const Symbol &symbol, unsigned width);
		void                   useWidthAnnotation (const TypeReference &reference, const Symbol &owner);
		void                   useType (const ResolvedType &type, const Symbol &context, const TokenSpan &where);
		const GenericInstance *useCallable (const Symbol &symbol, const Substitutions &arguments, const Symbol &context, const TokenSpan &where,
		                                    const ResolvedType *stateHost = nullptr, unsigned operatorWidth = 0);
		void                   useDispatch (const CallDispatch &dispatch, const Substitutions &arguments, const Symbol &context, const TokenSpan &where);
		const Symbol          *constructorFor (const ResolvedType &type, const ResultTypes &parameters, const Symbol *access) const;
		Candidate              boundMethod (const ExpressionInfo &call, const ResolvedType &receiver, const Substitutions &arguments) const;
		bool                   accessible (const Candidate &candidate, const Symbol &context) const;
		const TypeDispatch    &dispatchFor (const ResolvedType &receiver) const;
		bool                   hasStateName (const Symbol &context, std::string_view name) const;
		const BodyFacts       &openBody (const ResolvedType *attachment) const;
		const GenericInstance *guaranteeOwner (const Symbol &guarantee, const Substitutions &arguments, const Symbol &context, const TokenSpan &where);

	private:
		[[nodiscard]] const Symbol *inaccessibleDeclaration (const Symbol &symbol, const Symbol &context) const;
		void                        resolveSignatures ();
		void                        checkBodies ();
		void                        checkHeapCalls (const BodyFacts &facts) const;
		void                        resolveHeapReturns ();

		struct HeapReturn {
			DeclarationInfo       *signature;
			const Expression      *site;
			const DeclarationInfo *producer;
			bool                   explicitCell;
		};

		struct HeapResultBinding {
			BodyFacts                *facts;
			const BindingDeclaration *binding;
			const DeclarationInfo    *producer;
		};

		std::vector<HeapReturn>                          v_heapReturns;
		std::vector<HeapResultBinding>                   v_heapBindings;
		void                                             checkInstantiatedBounds ();
		[[nodiscard]] const Symbol                      *entryPoint () const;
		bool                                             b_hasReferenceDeclarations = false;
		std::map<PrimitiveFamily, const Symbol *>        m_primitiveFamilies;
		const Symbol                                    *sym_owningList = nullptr;
		std::set<std::string, std::less<>>               s_operatorNames;
		std::vector<LifetimeBody>                        v_lifetimeBodies;
		std::map<ResolvedType, std::set<const Symbol *>> m_initializationEffects;
		void                                             checkLifetimes ();

		struct FormatterDefault {
			ResultTypes        bounds;
			TokenSpan          receiver;
			const Token       *parameter;
			std::exception_ptr followingError;
		};

		std::vector<FormatterDefault> v_formatterDefaults;
		std::set<ResolvedType>        s_formatterClasses;
		void                          collectFormatterClasses ();
		void                          useFormatterClass (const ResolvedType &type);
		[[nodiscard]] bool            hasFormatterClass (const ResultTypes &bounds) const;
		void                          checkFormatterDefaults () const;

		struct ByArguments {
			bool operator()(const std::shared_ptr<const TypeArguments> &left, const std::shared_ptr<const TypeArguments> &right) const {
				return left->values < right->values;
			}
		};

		mutable std::set<std::shared_ptr<const TypeArguments>, ByArguments> s_arguments;
		[[nodiscard]] DeclarationInfo                                       specialize (DeclarationInfo info, const Substitutions &arguments) const;

		struct InstanceUse {
			InstanceKey key;
			TokenSpan   where;
		};

		struct InstanceWork {
			const InstanceKey  &key;
			GenericInstance    *instance{};
			const InstanceWork *parent{};
			TokenSpan           where;
			std::size_t         depth{};
		};

		std::unordered_map<const Symbol *, std::vector<InstanceUse>> m_uses;

		struct DispatchUse {
			CallDispatch call;
			TokenSpan    where;
		};

		using DispatchUses = std::map<InstanceKey, DispatchUse>;
		DispatchUses             m_dispatchUses;
		std::set<ResolvedType>   s_receivers;
		void                     registerReceiver (const ResolvedType &receiver);
		void                     instantiateTargets (const InstanceKey &key, const DispatchUse &use, const ResolvedType &receiver);
		std::set<InstanceKey>    s_templates;
		std::deque<InstanceWork> q_templates, q_instances;
		const InstanceWork      *iw_active        = nullptr;
		std::size_t              st_openTemplates = 0, st_closedTemplates = 0, st_instances = 0;
		using StorageFields = std::vector<StructLayout::Field>;

		struct ArrayAllocation {
			ResolvedType  type;
			std::uint64_t count;
			TokenSpan     where;
		};

		std::vector<ArrayAllocation>          v_arrayLiterals;
		std::map<ResolvedType, StorageFields> m_storage;
		[[nodiscard]] const Symbol           *instanceOwner (const Symbol &symbol) const;
		[[nodiscard]] bool                    isTemplate (const Symbol &symbol) const;
		[[nodiscard]] Substitutions           instanceArguments (const InstanceKey &key) const;
		[[nodiscard]] bool                    hasConstructorProof (const ResolvedType &type, const ResultTypes &parameters) const;
		void                                  checkInstances ();
		void                                  completeInstance (const InstanceWork &work);
		void                                  checkStorage () const;
		void                                  layoutStruct (const ResolvedType &type, const StorageFields &fields) const;
		void                                  collectSignature (const Symbol &symbol);
		void                                  useDeclaredBounds (const Symbol &symbol, const Substitutions &arguments);
		void                                  visitTypeMembers (const ResolvedType &type, const Substitutions &arguments, GenericInstance *instance);
		const GenericInstance                *useInstance (InstanceKey key, const Symbol &context, const TokenSpan &where);
		const GenericInstance                *enqueue (InstanceKey key, const TokenSpan &where, bool symbolic);
		std::vector<Names>                    v_names;
		std::vector<Names>                    v_reexports;
		struct NamespaceImport;
		using NamespaceImports = std::map<std::string, NamespaceImport>;

		struct NamespaceImport {
			const Token     &name;
			Names            members{};
			NamespaceImports children{};
		};

		std::map<std::size_t, NamespaceImports>     m_namespaceImports;
		std::map<const Symbol *, const Names *>     m_localNamespaceImports;
		void                                        installNamespaceImports (std::size_t file, Names &scope, NamespaceImports &imports);
		[[nodiscard]] bool                          inStandardNamespace (const DeclarationInfo &info) const;
		[[nodiscard]] QualifiedScope                namespaceScope (const Symbol &space, std::size_t file) const;
		[[nodiscard]] std::optional<QualifiedScope> declaredNamespace (const Candidates &symbols, std::size_t file) const;
		Candidates                                  v_order;
		// A unit can be reached through several imports. Only selections from the standard library confer a library path.
		using LibraryPaths = std::map<std::size_t, std::set<std::string, std::less<>>>;
		LibraryPaths m_libraryPaths;
		void         loadImports (const NativeModules &modules);
		void         registerIntrinsics ();
		void         checkIntrinsicSignature (const Symbol &symbol, LibraryIntrinsic operation) const;
		void         registerScope (const SymbolScope &scope, std::size_t file, const Symbol *owner, const Symbol *enclosingNamespace = nullptr);
		void         resolveDeclaration (const Symbol &symbol);
		void         appendArraySuffixes (ResolvedType &type, const std::vector<ParsedArraySuffix> &written, const Symbol &context) const;
		ResolvedType resolveType (const TypeReference &reference, const Symbol &context, unsigned depth, bool allowOpen,
		                          std::set<const TypeParameterDeclaration *> &activeDefaults, unsigned operatorWidth = 0) const;
		void         checkParameterNames (const Symbol &symbol) const;
		void         checkDeclaredBounds (const TypeParameterDeclaration &parameter, const Symbol &symbol) const;
		void         checkArrayBound (const TypeParameterDeclaration &parameter, const ResolvedType &shape, const TokenSpan &where) const;
		void         checkDeclarations ();
		void         checkInheritance () const;
		bool         usesSpecializedDeclarations () const;
		void         checkOverload (const Symbol &symbol, const Substitutions &arguments, const TokenSpan *application) const;
		mutable std::map<ResolvedType, TypeDispatch> m_dispatch;
		using MethodGroup  = std::vector<MethodRef>;
		using MethodGroups = std::map<std::string, std::vector<MethodGroup>, std::less<>>;

		struct ClassMethodMatch {
			MethodSlot      &slot;
			const MethodRef &implementation;
		};

		[[nodiscard]] std::optional<ClassMethodMatch> findClassMethod (const MethodRef &contract, TypeDispatch &table) const;

		void          buildMethods (const ResolvedType &receiver, TypeDispatch &table) const;
		void          addClassMethod (const MethodRef &method, const MethodGroups &requirements, TypeDispatch &table) const;
		void          mergeRequirements (const ResolvedType &receiver, const MethodGroup &group, TypeDispatch &table) const;
		void          implementRequirements (const ResolvedType &receiver, const MethodGroup &group, const MethodRef &contract, const MethodGroup &defaults,
		                                     TypeDispatch &table) const;
		void          buildStates (const ResolvedType &receiver, TypeDispatch &table) const;
		void          publishDispatch () const;
		void          checkPublicSurface (const Symbol &symbol, const Symbol *exportingHost = nullptr, const DeclarationInfo *specialization = nullptr) const;
		bool          sameMethod (const MethodRef &left, const MethodRef &right, bool results = false) const;
		Substitutions methodArguments (const MethodRef &source, const Symbol &target) const;
		bool          sameMethodBounds (const MethodRef &left, const MethodRef &right, bool constructorContracts = false) const;
		bool          sameTypeDefaults (const MethodRef &left, const MethodRef &right) const;
		void          inheritMethodBounds (const MethodRef &body, const MethodRef &contract, Code code) const;

		struct ParameterContract {
			const TypeParameterDeclaration *parameter;
			Substitutions                   arguments;
		};

		using ParameterContracts = std::map<const TypeParameterDeclaration *, ParameterContract>;
		mutable ParameterContracts                           m_parameterContracts;
		mutable std::map<const Symbol *, ParameterContracts> m_attachmentContracts;
		std::unordered_map<const Symbol *, ResultTypes>      m_stateHosts;
		const ResolvedType                                  *rt_activeAttachment = nullptr;
		const Symbol                                        *standaloneState (const Symbol &member) const;
		void checkAttachedBody (const Symbol &member, const ResolvedType &host, BodyFacts &facts, const Substitutions &arguments, DeclarationInfo &signature);
		ParameterContract                  parameterContract (const TypeParameterDeclaration &parameter) const;
		bool                               acceptsBound (const ResolvedType &required, const ResolvedType &actual) const;
		bool                               sameSignature (const Candidate &left, const Candidate &right, bool includeResults = false) const;
		void                               checkBodyOf (const Symbol &symbol);
		std::set<const Symbol *>           s_checking, s_checked;
		std::map<InstanceKey, ResultTypes> m_widthResults;
		std::set<InstanceKey>              s_inferringWidths;
		std::map<std::pair<const Symbol *, unsigned>, GenericInstance>       m_widthTemplates;
		std::vector<std::pair<const TypeReference *, const Symbol *>>        v_widthAnnotations;
		mutable bool                                                         b_hasTypeApplications = false;
		void                                                                 checkWidthAnnotations () const;
		std::unordered_map<const TypeParameterDeclaration *, const Symbol *> m_genericOwners;
		using Guarantees = std::unordered_map<const TypeParameterDeclaration *, Candidates>;
		Guarantees m_guarantees;
	};

}
