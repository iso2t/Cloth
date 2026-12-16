// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/type/type_parameters.hpp>
#include <semantic/c_interop.hpp>
#include <semantic/native_module.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/resolved_type.hpp>
#include <semantic/storage_path.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

namespace cloth {

	struct BinaryExpression;
	struct CallArgument;
	struct ClassParentClause;
	struct FunctionBlockExpression;
	struct GenericInstance;
	struct GuardedReceiver;
	struct ForStatement;
	struct LoopTarget;
	struct LoopJumpStatement;
	struct TypeCheckExpression;

	enum class LibraryIntrinsic {
		ConsoleWrite,
		ConsoleWriteError,
		ConsoleReadLine,
		SystemExit,
		SystemExitMessage,
		CharCodePoint,
		CharFormat,
		CharWhitespace,
		CharLetter,
		CharDigit,
		CharUpper,
		CharLower,
		CharMapCase,
		StringFind,
		StringMatchesAffix,
		StringCharAt,
		StringSubstring,
		StringToChars,
		StringSplit,
		StringEncodeChars,
		StringConcatParts,
		FormatParts,
		FormatJoin,
		FormatScalar,
		FormatText,
		IntegerLeadingZeros,
		IntegerTrailingZeros,
		IntegerToStringRadix,
		FloatAbs,
		FloatFormat,
		MathSin,
		MathCos,
		MathTan,
		MathAtan2,
		NumericError,
		NumericOrdered,
		DecodeUtf8,
		FileOpen,
		FileRead,
		FileClose,
		FileSeek,
		FileOpenWrite,
		FileWrite,
		FileCloseChecked,
		PathDirectoryStatus,
		PathReadDirectory,
		OwnershipAcquire,
		OwnershipRelease,
		OwnershipDelete,
		OwnershipCheckMutation,
		OwnershipSetCleanup,
		MemoryMove,
		MemoryFree
	};

	inline bool consumesHeapOwner (std::optional<LibraryIntrinsic> operation) {
		return operation == LibraryIntrinsic::MemoryMove || operation == LibraryIntrinsic::MemoryFree;
	}

	inline bool exitsProcess (std::optional<LibraryIntrinsic> operation) {
		return operation == LibraryIntrinsic::SystemExit || operation == LibraryIntrinsic::SystemExitMessage;
	}

	inline std::span<const std::string_view> fileErrorCases (LibraryIntrinsic operation) {
		static constexpr std::string_view cases[] = { "InvalidPath", "NotFound",   "PermissionDenied", "OpenFailed", "AlreadyOpen",
		                                              "NotOpen",     "ReadFailed", "SeekFailed",       "WriteFailed" };
		switch (operation) {
			case LibraryIntrinsic::FileOpen:
			case LibraryIntrinsic::FileOpenWrite:
			case LibraryIntrinsic::FileRead:
			case LibraryIntrinsic::FileClose:
				// These runtime operations only use the original seven FileError cases.
				return std::span{ cases }.first<7>();
			case LibraryIntrinsic::FileSeek:
				return std::span{ cases }.first<8>();
			case LibraryIntrinsic::FileWrite:
			case LibraryIntrinsic::FileCloseChecked:
				return cases;
			default:
				return {};
		}
	}

	struct DeclarationInfo {
		std::size_t   file;
		const Symbol *owner;
		// The lexical namespace is independent of the declaring type or state.
		const Symbol                   *enclosingNamespace = nullptr;
		ResultTypes                     parameters         = {};
		ResultTypes                     returns            = {};
		ResultTypes                     parents            = {};
		std::optional<ResolvedType>     value              = {};
		const Symbol                   *attachedState      = nullptr;
		bool                            inferResult        = false;
		const Symbol                   *primaryConstructor = nullptr;
		std::optional<LibraryIntrinsic> intrinsic          = {};
		// Ordinary Cloth functions can receive a caller's heap cell in a value parameter.
		bool                                 acceptsHeapArguments   = false;
		std::map<std::size_t, const Token *> requiredHeapParameters = {};
		const Expression                    *heapReturn             = nullptr;
		// A secondary constructor can bind its primary call without changing an existing object's ownership.
		bool delegationPreservesOwnership = false;
		// A single borrowed result keeps the innermost layers of this parameter. No source means null or no returning path.
		std::optional<std::size_t> borrowResultSource = {};
		// Omitted pointer arguments can borrow from an earlier parameter, including through another default.
		std::map<std::size_t, std::size_t>       pointerDefaultSources = {};
		[[nodiscard]] std::optional<std::size_t> borrowResultArgument (std::span<const std::size_t> parameterForArgument) const;

		// Fields, state payloads (including void), enum cases and operator selectors have a type after resolution.
		[[nodiscard]] const ResolvedType &requireValueType () const;
	};

	// Stored paths select storage in the enclosing instance. Indirect paths continue
	// through a reference or a user-defined index operation.
	enum class ReceiverFieldPath { None, Stored, Indirect };

	enum class ResultKind { Empty, Single, Multiple, Never };

	// The owner distinguishes applications of the same generic method declaration.
	struct MethodRef {
		const Symbol *symbol;
		ResolvedType  owner;
		bool          operator==(const MethodRef &) const = default;
	};

	enum class DispatchKind { Direct, Virtual, Interface, State };

	struct MethodSlot {
		MethodRef                contract;
		std::optional<MethodRef> implementation;
		DispatchKind             kind;
	};

	struct InterfaceTarget {
		ResolvedType view;
		MethodRef    contract;
		MethodRef    implementation;
	};

	struct StateSelection {
		const Symbol *selection;
		const Symbol *definition;
		ResolvedType  owner;
		ResolvedType  payload;
	};

	struct StateMethod {
		MethodRef contract;
		// Each key is a supported state selection on this host.
		std::map<const Symbol *, MethodRef> implementations;
	};

	struct ReferenceEquality {
		MethodRef    method;
		ResolvedType parameter;
		// Later candidates that can also match the peer without losing on specificity.
		ResultTypes competingPeers = {};
	};

	using StateSelections = std::map<std::string, StateSelection, std::less<>>;
	struct CallDispatch;

	struct TypeDispatch {
		std::vector<MethodSlot>                            methods;
		std::vector<ResolvedType>                          interfaces;
		std::vector<InterfaceTarget>                       interfaceTargets;
		StateSelections                                    states;
		const Symbol                                      *initialState = nullptr;
		std::vector<StateMethod>                           stateMethods;
		std::map<Operator, std::vector<ReferenceEquality>> referenceEquality;
		std::optional<MethodRef>                           formatter = {};
		[[nodiscard]] const MethodRef                     *methodTarget (const CallDispatch &call) const;
		[[nodiscard]] const StateMethod                   *stateTarget (const MethodRef &contract) const;
	};

	// The static receiver and contract select a slot in the concrete receiver's dispatch table.
	struct CallDispatch {
		DispatchKind  kind;
		ResolvedType  receiver;
		MethodRef     contract;
		const Symbol *qualifier = nullptr;
	};

	struct ReceiverChecks {
		// A method captures its receiver before arguments. Their effects can require a second check at dispatch.
		bool          beforeArguments = false;
		bool          atAccess        = false;
		bool          activeState     = false;
		const Symbol *knownState      = nullptr;
	};

	struct ControlFlow {
		bool                         fallsThrough = true;
		bool                         canReturn    = false;
		std::set<const LoopTarget *> breaks, continues;
	};

	struct IntegerConstant {
		IntegerValue magnitude;
		bool         negative                                  = false;
		bool         operator==(const IntegerConstant &) const = default;
	};

	using NumericConstant = std::variant<std::monostate, IntegerConstant, double>;

	struct RangeConstant {
		NumericConstant lower, upper;
		bool            upperInclusive;

		[[nodiscard]] bool            empty () const;
		[[nodiscard]] bool            contains (const NumericConstant &value) const;
		[[nodiscard]] NumericConstant field (std::string_view name) const;
		bool                          operator==(const RangeConstant &) const = default;
	};

	using ConstantValue = std::variant<NumericConstant, std::string, RangeConstant>;

	enum class ProviderKind { Type, Format, StorageSize, ArraySize, StringSize, Minimum, Maximum, EnumName, EnumValues, Metadata };
	enum class MetadataQuery { Element, Rank, Extent, Width, IsArray, HasExtent, IsUnsigned, IsNumeric };
	enum class ArrayMutation { Append, Insert, RemoveAt, Clear, Reserve };

	struct ProviderSelection {
		ProviderKind                 kind;
		ResolvedType                 receiver;
		bool                         typeReceiver;
		std::optional<MetadataQuery> metadata          = {};
		bool                         callsFormatter    = false;
		std::optional<MethodRef>     formatter         = {};
		const GenericInstance       *formatterInstance = nullptr;
	};

	struct IndexedAccess {
		const Symbol          *operation;
		const GenericInstance *operationInstance;
		const Symbol          *validator;
		const GenericInstance *validatorInstance;
		Substitutions          arguments;
	};

	enum class RangeOperation { Construct, Membership, Equal };

	struct OperatorSelection {
		const Symbol          *symbol;
		const GenericInstance *instance;
		bool                   rightReceiver = false;
	};

	// Local depths start at one. Depth zero without a parameter denotes an absent target.
	// A caller region names a parameter and its pointer layer.
	// Caller storage outlives the call, but separate caller regions have no known lifetime ordering.
	struct StorageRegion {
		std::size_t  depth     = 0;
		const Token *parameter = nullptr;

		bool operator==(const StorageRegion &) const = default;

		[[nodiscard]] bool absent () const {
			return !parameter && depth == 0;
		}

		[[nodiscard]] bool outlives (const StorageRegion &destination) const {
			if (destination.parameter) return *this == destination;
			return parameter || depth <= destination.depth;
		}
	};

	struct PointerBorrow {
		// Innermost target first. A null pointer carries no target.
		std::vector<StorageRegion> regions = {};
		BorrowTarget               target  = {};

		[[nodiscard]] bool absent () const {
			return regions.empty() || regions.back().absent();
		}
	};

	struct AddressableStorage {
		ResolvedType  type;
		StorageRegion region;
		bool          writable;
		BorrowTarget  target = {};
		// An inline field or cell can need its enclosing immutable local materialized.
		const Token *backingLocal    = nullptr;
		bool         objectField     = false;
		bool         growableElement = false;
		// The current value of a pointer can outlive what a later store in this slot must guarantee.
		std::optional<StorageRegion> pointerSlotRegion = {};
		[[nodiscard]] PointerBorrow  addressBorrow (std::vector<StorageRegion> slotRegions) const;
	};

	// A heterogeneous formatting call uses the same formatValue<T> as the library's array loop.
	struct FormatCall {
		const Symbol                        *renderer;
		std::size_t                          patternIndex;
		std::vector<const GenericInstance *> instances;
	};

	struct ExpressionInfo {
		ResultTypes   types;
		const Symbol *symbol  = nullptr;
		const Token  *binding = nullptr;
		// The owning local consumed by a direct std::move or std::free call.
		const Token *consumedOwner = nullptr;
		// A direct call in a receiving position adopts the cell if its resolved body returns ownership.
		const DeclarationInfo *heapResult = nullptr;
		// Earlier owner slots that a call can return to this caller.
		std::set<const Token *> heapSources = {};
		// Owns the labels, default expressions and generic parameters used to bind this call.
		const Symbol *argumentContract = nullptr;
		// A typed argument position can refine a generic result that fell back to a type default.
		bool resultUsesTypeDefault = false;
		// The call's name references the local holding the function to invoke.
		bool callsLocal = false;
		// The left operand of '::' names a module or namespace and has no runtime value.
		bool qualifiedName = false;
		// Supplied expressions stay in source order. Omitted parameters follow in declaration order.
		std::vector<std::size_t> parameterForArgument = {};
		std::vector<std::size_t> omittedParameters    = {};
		// Owns the array literal formed from trailing positional arguments, including an empty collection.
		std::shared_ptr<const std::vector<CallArgument>> groupedArguments  = {};
		std::shared_ptr<const FormatCall>                formatCall        = {};
		bool                                             fallsThrough      = true;
		Substitutions                                    typeArguments     = {};
		ReceiverFieldPath                                receiverFieldPath = ReceiverFieldPath::None;
		// The read-only declaration containing this value, including inline struct fields and array elements.
		const Symbol               *finalField       = nullptr;
		const GenericInstance      *instance         = nullptr;
		const GenericInstance      *contractInstance = nullptr;
		std::optional<ResolvedType> representedType  = std::nullopt;
		// The resolved right-hand type of a built-in type test, including symbolic generic parameters.
		std::optional<ResolvedType> testedType = std::nullopt;
		// The checker resolves primitive conformance to a nominal interface before native type testing.
		bool                        primitiveMatchesTest = false;
		std::optional<CallDispatch> dispatch             = std::nullopt;

		ReceiverChecks receiverChecks = {};
		// A generic intersection can require liveness validation even for an identity comparison.
		bool checkedIdentity = false;
		// A generic comparison can call the concrete type's public equality operator.
		bool genericEquality = false;
		// A field, array element or open type parameter may invoke user-defined equality.
		bool nestedEqualityMayCall = false;
		// Array leaves use logical equality even when the outer comparison is inequality.
		std::optional<OperatorSelection> elementEquality    = {};
		std::optional<OperatorSelection> structEquality     = {};
		bool                             callsClassEquality = false;
		bool                             negateEquality     = false;
		bool                             liftedEquality     = false;
		bool                             rightReceiver      = false;
		// Built-in && and || branch after the left operand and its optional context.
		bool shortCircuit = false;
		// Built-in boolean equality compares present payloads by truth value (zero or nonzero).
		bool booleanEquality = false;
		// Built-in comparisons use this operand type after contextual typing. Nullable equality retains its presence tag.
		std::optional<ResolvedType>      comparisonType = {};
		std::optional<OperatorSelection> leftContext = {}, rightContext = {};
		NumericConstant                  numericConstant    = {};
		bool                             invalidNumericCast = false;
		std::optional<IndexedAccess>     indexed            = {};
		std::optional<RangeOperation>    range              = {};
		std::optional<ArrayMutation>     arrayMutation      = {};
		// All paths that yield a string agree on this text. Evaluating the expression can still have effects.
		std::shared_ptr<const std::string> knownText = {};
		// Known extents for each result, independent of the declared or overload-selected type.
		ResultTypes                               arrayShapes        = {};
		std::vector<std::optional<ResolvedType>>  representedResults = {};
		PointerBorrow                             borrow             = {};
		std::optional<AddressableStorage>         storage            = {};
		[[nodiscard]] std::vector<StorageRegion>  slotRegions () const;
		[[nodiscard]] const AddressableStorage   *referenceStorage (const ResolvedType &target, bool writable) const;
		[[nodiscard]] std::optional<ResolvedType> representedAt (std::size_t slot) const;

		[[nodiscard]] std::optional<bool> integerTruth () const;
		[[nodiscard]] ResultKind          resultKind () const;
		[[nodiscard]] bool                suppliesHeapCell (const Expression &expression) const;

		[[nodiscard]] bool constantField () const {
			return finalField && finalField->kind == SymbolKind::Constant;
		}

		[[nodiscard]] const std::vector<CallArgument> &boundArguments (const std::vector<CallArgument> &written) const {
			return groupedArguments ? *groupedArguments : written;
		}

		static ExpressionInfo never ();
	};

	struct DefaultEffects {
		bool fallsThrough;
		bool mayCallOrMutate;
	};

	enum class IterationKind { Array, Range, Snapshot };

	struct Iteration {
		IterationKind                 kind;
		ResolvedType                  element;
		std::optional<ExpressionInfo> snapshot  = {};
		const Symbol                 *slots     = nullptr;
		const Symbol                 *slotValue = nullptr;
	};

	using ExpressionFacts = std::unordered_map<const Expression *, ExpressionInfo>;

	// Each read evaluates the whole block and selects this binding's result.
	struct DeferredBinding {
		const FunctionBlockExpression *block;
		std::size_t                    resultIndex;
	};

	struct BindingConstraint : RangeConstant {
		TokenSpan span;
	};

	struct BodyFacts {
		// A provider can select a different operation in each specialization of the same syntax.
		std::unordered_map<const Expression *, ProviderSelection>           providers;
		std::unordered_map<const Expression *, ProviderSelection>           textConversions;
		std::unordered_map<const ForStatement *, Iteration>                 iterations;
		std::unordered_map<const Token *, ResolvedType>                     arrayConstraints;
		std::unordered_map<const Symbol *, std::vector<const Expression *>> enumPayloads;
		std::unordered_map<const ParameterDeclaration *, DefaultEffects>    defaultEffects;
		std::unordered_map<const Statement *, ControlFlow>                  controlFlow;
		std::unordered_map<const LoopJumpStatement *, const LoopTarget *>   jumpTargets;
		std::unordered_map<const Statement *, ReceiverChecks>               writeChecks;
		ExpressionFacts                                                     expressions;
		std::unordered_map<const ClassParentClause *, ExpressionInfo>       parentConstructors;
		std::unordered_map<const Token *, ResolvedType>                     localTypes;
		// All owners of the same cell refer back to the binding that allocated it.
		std::unordered_map<const Token *, const Token *> heapOwners;
		// A named value borrowed by reference needs one stable slot even when the binding is immutable.
		std::set<const Token *> referencedLocals;
		// A write through this guard needs the captured storage as well as the value tested for presence.
		std::set<const GuardedReceiver *> writableGuards;
		// A struct call through this guard borrows the selected cell for the duration of the call.
		std::set<const GuardedReceiver *> structReceiverGuards;
		// Another spelling can change the presence, object identity, or pointer target held in these slots.
		std::set<const Token *>                              aliasedAddressSlots;
		std::unordered_map<const Token *, BindingConstraint> bindingConstraints;
		// Writes needing a runtime membership check, keyed by the individual destination token.
		std::unordered_map<const Token *, const Token *>   constraintChecks;
		std::unordered_map<const Token *, DeferredBinding> deferredBindings;
		// An "is" target can resolve to a value after parsing. Keep that expression alive with its bindings.
		std::unordered_map<const TypeCheckExpression *, std::shared_ptr<const BinaryExpression>> valueTests;
		std::unordered_map<const Statement *, ExpressionInfo>                                    writes;
		std::unordered_map<const Token *, const Token *>                                         references;

		// Immediate uses of self retain receiver access through built-in casts.
		[[nodiscard]] bool                     isDirectReceiver (const Expression &expression) const;
		[[nodiscard]] const ProviderSelection *providerFor (const Expression &expression) const;
	};

	struct InstanceKey {
		const Symbol               *declaration;
		std::optional<ResolvedType> receiver;
		ResultTypes                 arguments;
		unsigned                    operatorWidth = 0;

		std::strong_ordering operator<=>(const InstanceKey &other) const;
	};

	struct GenericInstance {
		DeclarationInfo                        signature;
		BodyFacts                              body;
		std::map<const Symbol *, ResolvedType> fields;
		// A constructor bound owns its parameter labels and defaults, even when the concrete constructor differs.
		std::map<const Symbol *, DeclarationInfo> constructorContracts;
	};

	struct StructLayout {
		struct Field {
			ResolvedType  type;
			const Symbol *symbol;
		};

		StorageLayout                           storage;
		std::map<const Symbol *, std::uint64_t> fieldOffsets;
		// Positional initializers use declaration order and the concrete field types of this application.
		std::vector<Field> fields;
	};

	struct DerivedStructEquality {
		std::shared_ptr<const CallableSignature> declaration;
		Symbol                                   symbol;
	};

	struct CheckedProgram : BodyFacts {
		explicit CheckedProgram (SymbolTable entry, TargetLayout layout = {}, std::filesystem::path standardLibraryRoot = {},
		                         ProgramKind kind = ProgramKind::Library, const NativeModules &modules = {});
		const TargetLayout          layout;
		const std::filesystem::path standardLibraryRoot;
		const ProgramKind           kind;
		const bool                  recordExternInterfaces;
		// The numeric interface from the standard library, distinguished from user declarations named Number.
		const Symbol *numberInterface          = nullptr;
		const Symbol *numberConstraintState    = nullptr;
		const Symbol *rangeStruct              = nullptr;
		const Symbol *entryPoint               = nullptr;
		bool          borrowsObjectFields      = false;
		bool          borrowsArrayElements     = false;
		bool          borrowsConstrainedLocals = false;
		// Named library entry units share an ABI identity with their separately compiled consumers.
		std::map<std::size_t, std::string> nativeModules;
		// C declarations owned by this compilation, including files with just a preamble.
		std::map<std::size_t, std::vector<const Symbol *>> cInteropUnits;
		std::map<const Symbol *, CInteropSignature>        cInteropSignatures;

		// Own the declarations and stable instances referenced by the body facts.
		std::vector<std::unique_ptr<const SymbolTable>> units;
		std::deque<Symbol>                              constructorRequirements;
		// Generated equality bodies have the same lifetime as user-defined operators.
		std::map<const Symbol *, DerivedStructEquality>     structEqualities;
		std::unordered_map<const Symbol *, DeclarationInfo> declarations;
		std::unordered_map<const Symbol *, ConstantValue>   constants;
		std::map<InstanceKey, GenericInstance>              instances;
		std::map<ResolvedType, TypeDispatch>                dispatchTables;
		std::map<ResolvedType, StructLayout>                structLayouts;

		[[nodiscard]] bool isNumber (const ResolvedType &type) const {
			return numberInterface && type.declaration == numberInterface && type.suffixes.empty();
		}

		[[nodiscard]] const ResolvedType *rangeEndpoint (const ResolvedType &type) const;
		[[nodiscard]] bool                supportsConstant (const ResolvedType &type) const;

		// A Number view can observe the standard state through a public class attachment.
		[[nodiscard]] const Symbol *stateIdentity (const Symbol *selection) const {
			return numberConstraintState && selection->visibility == Visibility::Public && declarations.at(selection).attachedState == numberConstraintState ?
			           numberConstraintState :
			           selection;
		}

		[[nodiscard]] const StateMethod           *stateTarget (const TypeDispatch &table, const CallDispatch &call) const;
		[[nodiscard]] const GenericInstance       *typeInstance (const ResolvedType &type) const;
		[[nodiscard]] std::optional<StorageLayout> storageLayout (const ResolvedType &type) const;
		// The selected explicit value or default for this payload field, indexed by case tag.
		[[nodiscard]] std::vector<const Expression *> enumFieldValues (const Symbol &field) const;
		// Contiguous element storage, excluding the array descriptor. One element gives the stride.
		[[nodiscard]] std::optional<StorageLayout> arrayDataLayout (const ResolvedType &array, std::uint64_t count) const;
		// A standalone state keeps its lexical scope. State selections in its body belong to each attaching class.
		std::map<ResolvedType, BodyFacts> attachmentBodies;
	};
}
