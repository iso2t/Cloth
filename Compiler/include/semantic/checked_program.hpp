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
#include <semantic/native_module.hpp>
#include <semantic/program_kind.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

namespace cloth {

struct BinaryExpression;
struct ClassParentClause;
struct EnumDeclaration;
struct FunctionBlockExpression;
struct GenericInstance;
struct ForStatement;
struct LoopTarget;
struct LoopJumpStatement;
struct StructDeclaration;
struct TypeArguments;
struct TypeCheckExpression;

struct NullableSuffix {
	auto operator<=>(const NullableSuffix &) const = default;
};

struct ArraySuffix {
	// An absent extent denotes an open dimension. Zero is a fixed extent.
	std::optional<std::uint64_t> extent;

	bool                 operator==(const ArraySuffix &) const = default;
	std::strong_ordering operator<=>(const ArraySuffix &other) const;
};

struct PointerSuffix {
	bool readOnlyTarget                           = false;
	auto operator<=>(const PointerSuffix &) const = default;
};

struct ReferenceSuffix {
	auto operator<=>(const ReferenceSuffix &) const = default;
};

using TypeSuffix = std::variant<NullableSuffix, ArraySuffix, PointerSuffix, ReferenceSuffix>;
std::string suffixSpelling (const TypeSuffix &suffix);

struct ResolvedType {
	std::string                          name;
	const Symbol                        *declaration = nullptr;
	const TypeParameterDeclaration      *parameter   = nullptr;
	std::shared_ptr<const TypeArguments> application;
	// For an inferred function type, arguments() holds parameter types followed by result types.
	std::optional<std::size_t> functionArity;
	// Suffixes are ordered from the element outward, so int?[] differs from int[]?.
	std::vector<TypeSuffix>  suffixes;
	unsigned                 width = 0;
	// A symbolic leaf of a nullable or array bound selects its payload from the eventual argument.
	std::size_t projectedSuffixes = 0;
	// An override can inherit this bound while retaining its own parameter identity.
	bool inheritedSignedInteger = false;

	explicit ResolvedType (std::string name = {});
	explicit ResolvedType (Keyword keyword);
	bool                                           operator==(const ResolvedType &other) const;
	std::strong_ordering                           operator<=>(const ResolvedType &other) const;
	[[nodiscard]] const std::vector<ResolvedType> &arguments () const;

	[[nodiscard]] bool function () const {
		return functionArity.has_value() && suffixes.empty();
	}

	[[nodiscard]] std::span<const ResolvedType> functionParameters () const {
		if (!functionArity) return {};
		return std::span{ arguments() }.first(*functionArity);
	}

	[[nodiscard]] std::span<const ResolvedType> functionResults () const {
		if (!functionArity) return {};
		return std::span{ arguments() }.subspan(*functionArity);
	}

	[[nodiscard]] bool                           dependent () const;
	[[nodiscard]] unsigned                       argumentDepth () const;
	void                                         visitApplications (const std::function<void(const ResolvedType &)> &visit) const;
	[[nodiscard]] bool                           nullable () const;
	[[nodiscard]] bool                           array () const;

	[[nodiscard]] bool pointer () const {
		return !suffixes.empty() && std::holds_alternative<PointerSuffix>(suffixes.back());
	}

	[[nodiscard]] bool readOnlyPointer () const {
		return pointer() && std::get<PointerSuffix>(suffixes.back()).readOnlyTarget;
	}

	// Count address layers in a pointer value. Presence tags carry no target lifetime.
	[[nodiscard]] std::size_t pointerDepth () const;

	[[nodiscard]] bool reference () const {
		return !suffixes.empty() && std::holds_alternative<ReferenceSuffix>(suffixes.back());
	}

	[[nodiscard]] std::size_t borrowDepth () const {
		return reference() ? element().pointerDepth() + 1 : pointerDepth();
	}

	[[nodiscard]] bool                           addressableScalar () const;
	[[nodiscard]] bool                           borrowableGrowableArray () const;
	[[nodiscard]] bool                           borrowableFixedArray () const;
	[[nodiscard]] bool                           byteBuffer () const;
	[[nodiscard]] std::optional<std::uint64_t>   arrayExtent () const;
	[[nodiscard]] bool                           integer () const;
	[[nodiscard]] std::optional<PrimitiveFamily> primitiveFamily () const;
	[[nodiscard]] bool                           unsignedInteger () const;
	[[nodiscard]] bool                           floating () const;
	[[nodiscard]] bool                           enumeration () const;
	[[nodiscard]] bool                           classReference () const;
	[[nodiscard]] bool                           objectReference () const;
	[[nodiscard]] bool                           payloadFreeEnum () const;
	// A typed destination normalizes a present integer to zero or one. Nullable destinations preserve absence.
	[[nodiscard]] bool         convertsIntegerToBool (const ResolvedType &source) const;
	[[nodiscard]] ResolvedType element () const;
	[[nodiscard]] std::string  spelling () const;
};

using ResultTypes   = std::vector<ResolvedType>;
using Substitutions = std::map<const TypeParameterDeclaration *, ResolvedType>;

// Canonical argument lists share nested types, including repeated uses of the same parameter.
struct TypeArguments {
	ResultTypes values;
	unsigned    depth;
	bool        dependent;
};

namespace semantic {
const StructDeclaration *asStruct (const Symbol *symbol);
// Returns the declaration for an unsuffixed enum type, or nullptr.
const EnumDeclaration *enumeration (const ResolvedType &type);
// Arrays and nullable arrays both carry a shape.
bool hasArrayShape (const ResolvedType &type);
// A range or nullable range carries its checked endpoint as its single type argument.
const ResolvedType *rangeEndpoint (const ResolvedType &type);
}

enum class LibraryIntrinsic {
	ConsoleWrite,
	ConsoleWriteError,
	ConsoleReadLine,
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
	OwnershipSetCleanup
};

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
	std::size_t                     file;
	const Symbol                   *owner;
	ResultTypes                     parameters         = {};
	ResultTypes                     returns            = {};
	ResultTypes                     parents            = {};
	std::optional<ResolvedType>     value              = {};
	const Symbol                   *attachedState      = nullptr;
	bool                            inferResult        = false;
	const Symbol                   *primaryConstructor = nullptr;
	std::optional<LibraryIntrinsic> intrinsic          = {};
	// A secondary constructor can bind its primary call without changing an existing object's ownership.
	bool delegationPreservesOwnership = false;
	// A single borrowed result keeps the innermost layers of this parameter. No source means null or no returning path.
	std::optional<std::size_t> borrowResultSource = {};
	// Omitted pointer arguments can borrow from an earlier parameter, including through another default.
	std::map<std::size_t, std::size_t> pointerDefaultSources = {};
	[[nodiscard]] std::optional<std::size_t> borrowResultArgument (std::span<const std::size_t> parameterForArgument) const;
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

enum class ProviderKind { Type, Format, StorageSize, ArraySize, StringSize, Minimum, Maximum, EnumName, EnumValues, Metadata };
enum class MetadataQuery { Element, Rank, Extent, Width, IsArray, HasExtent, IsUnsigned, IsNumeric };
enum class ArrayMutation { Append, Insert, RemoveAt, Clear, Reserve };

enum class BuiltinOperation { Exit };

// Operand expressions retain their source types. These are the types after the selected call's adapters.
struct BuiltinCall {
	BuiltinOperation operation;
	ResultTypes      parameters;
};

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

// An empty index matches any element. Field segments identify stored members by declaration.
using PlaceSegment = std::variant<const Symbol *, IntegerValue>;

struct BorrowTarget {
	const Token *slot = nullptr;
	// A local struct or fixed array owns the fields and cells in this path.
	const Token              *aggregateRoot                           = nullptr;
	std::vector<PlaceSegment> path                                    = {};
	auto                      operator<=>(const BorrowTarget &) const = default;

	[[nodiscard]] BorrowTarget commonWith (const BorrowTarget &other) const;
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
	const Token *backingLocal = nullptr;
	bool         objectField  = false;
	bool         growableElement = false;
	// The current value of a pointer can outlive what a later store in this slot must guarantee.
	std::optional<StorageRegion> pointerSlotRegion = {};
	[[nodiscard]] PointerBorrow  addressBorrow (std::vector<StorageRegion> slotRegions) const;
};

struct ExpressionInfo {
	ResultTypes   types;
	const Symbol *symbol  = nullptr;
	const Token  *binding = nullptr;
	// Owns the labels, default expressions and generic parameters used to bind this call.
	const Symbol *argumentContract = nullptr;
	// A typed argument position can refine a generic result that fell back to a type default.
	bool resultUsesTypeDefault = false;
	// The call's name references the local holding the function to invoke.
	bool callsLocal = false;
	// Supplied expressions stay in source order. Omitted parameters follow in declaration order.
	std::vector<std::size_t>    parameterForArgument = {};
	std::vector<std::size_t>    omittedParameters    = {};
	bool                        fallsThrough         = true;
	Substitutions               typeArguments        = {};
	ReceiverFieldPath           receiverFieldPath    = ReceiverFieldPath::None;
	const GenericInstance      *instance             = nullptr;
	const GenericInstance      *contractInstance     = nullptr;
	std::optional<ResolvedType> representedType      = std::nullopt;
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
	std::optional<ProviderSelection> provider           = {};
	std::optional<IndexedAccess>     indexed            = {};
	std::optional<RangeOperation>    range              = {};
	std::optional<ArrayMutation>     arrayMutation      = {};
	std::optional<BuiltinCall>       builtin            = {};
	// Known extents for each result, independent of the declared or overload-selected type.
	ResultTypes                               arrayShapes        = {};
	std::vector<std::optional<ResolvedType>>  representedResults = {};
	PointerBorrow                             borrow             = {};
	std::optional<AddressableStorage>         storage        = {};
	[[nodiscard]] std::vector<StorageRegion>  slotRegions () const;
	[[nodiscard]] const AddressableStorage   *referenceStorage (const ResolvedType &target, bool writable) const;
	[[nodiscard]] std::optional<ResolvedType> representedAt (std::size_t slot) const;

	[[nodiscard]] std::optional<bool> integerTruth () const;
	[[nodiscard]] ResultKind          resultKind () const;
	static ExpressionInfo             never ();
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

struct BindingConstraint {
	NumericConstant lower, upper;
	bool            upperInclusive;
	TokenSpan       span;
};

struct BodyFacts {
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
	// A named value borrowed by reference needs one stable slot even when the binding is immutable.
	std::set<const Token *>                                             referencedLocals;
	// Another spelling can replace the handle or pointer held in these slots.
	std::set<const Token *>                                             aliasedAddressSlots;
	std::unordered_map<const Token *, BindingConstraint>                bindingConstraints;
	// Writes needing a runtime membership check, keyed by the individual destination token.
	std::unordered_map<const Token *, const Token *>   constraintChecks;
	std::unordered_map<const Token *, DeferredBinding> deferredBindings;
	// An "is" target can resolve to a value after parsing. Keep that expression alive with its bindings.
	std::unordered_map<const TypeCheckExpression *, std::shared_ptr<const BinaryExpression>> valueTests;
	std::unordered_map<const Statement *, ExpressionInfo>                                    writes;
	std::unordered_map<const Token *, const Token *>                                         references;

	// Immediate uses of self retain receiver access through built-in casts.
	[[nodiscard]] bool isDirectReceiver (const Expression &expression) const;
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
	const Symbol *entryPoint               = nullptr;
	bool          borrowsObjectFields      = false;
	bool          borrowsArrayElements     = false;
	bool          borrowsConstrainedLocals = false;
	// Named library entry units share an ABI identity with their separately compiled consumers.
	std::map<std::size_t, std::string> nativeModules;
	// C declarations owned by this compilation, including files with just a preamble.
	std::map<std::size_t, std::vector<const Symbol *>> cInteropUnits;

	// Own the declarations and stable instances referenced by the body facts.
	std::vector<std::unique_ptr<const SymbolTable>> units;
	std::deque<Symbol>                              constructorRequirements;
	// Generated equality bodies have the same lifetime as user-defined operators.
	std::map<const Symbol *, DerivedStructEquality>     structEqualities;
	std::unordered_map<const Symbol *, DeclarationInfo> declarations;
	std::map<InstanceKey, GenericInstance>              instances;
	std::map<ResolvedType, TypeDispatch>                dispatchTables;
	std::map<ResolvedType, StructLayout>                structLayouts;

	[[nodiscard]] bool isNumber (const ResolvedType &type) const {
		return numberInterface && type.declaration == numberInterface && type.suffixes.empty();
	}

	// A Number view can observe the standard state through a public class attachment.
	[[nodiscard]] const Symbol *stateIdentity (const Symbol *selection) const {
		return numberConstraintState && selection->visibility == Visibility::Public &&
		                       declarations.at(selection).attachedState == numberConstraintState ?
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
