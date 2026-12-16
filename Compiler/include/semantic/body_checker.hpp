// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statements.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>

namespace cloth::semantic {

	enum class ElementEvidence { None, Literal, Defaulted, Typed };

	// A numeric expression can have an integer peer and a separate format for floating literals.
	struct FloatContext {
		bool                        contextual = false;
		std::optional<ResolvedType> type       = {};
	};

	ElementEvidence elementEvidence (const Expression &operand, const ExpressionFacts *facts = nullptr);
	class Analyzer;
	struct QualifiedScope;
	struct ArgumentProbe;
	struct CallMatch;
	struct CallSelection;

	class BodyChecker {
	public:
		BodyChecker (Analyzer &analyzer, const Symbol &context, BodyFacts &facts, const Substitutions &arguments, DeclarationInfo &signature,
		             const ResolvedType *attachment = nullptr, unsigned operatorWidth = 0);
		void check ();
		void inferOperatorResult ();
		void resolveDeclarationNames ();

	private:
		enum class ReceiverPhase { Ready, ConstructorDefault, Delegation, FieldInitializer };

		struct Receiver {
			ResolvedType                      type;
			bool                              isType       = false;
			ReceiverFieldPath                 fieldPath    = ReceiverFieldPath::None;
			const Symbol                     *finalField   = nullptr;
			bool                              fallsThrough = true;
			std::optional<ResolvedType>       represented  = {};
			std::optional<AddressableStorage> storage      = {};
		};

		struct GuardedPayload {
			const GuardedReceiver &node;
			ExpressionInfo         value;
		};

		struct CapturedOperand {
			const Expression      *node{};
			ExpressionInfo         value;
			const CapturedOperand *previous{};
		};

		const CapturedOperand *captured      = nullptr;
		const Expression      *validateAfter = nullptr;
		const Expression      *writeTarget   = nullptr;
		[[nodiscard]] bool     selectsDestination (const IndexExpression &index) const;
		IndexedAccess          indexAccess (const ExpressionInfo &operation, const TokenSpan &span) const;
		bool writeIndex (const Statement &statement, const ExpressionPtr &target, const ExpressionInfo &array, const Token &op, const ExpressionPtr &rhs,
		                 const ExpressionPtr &compound);
		[[nodiscard]] ResolvedType    shapeOf (const Expression &value, const ResolvedType &fallback, std::size_t slot = 0) const;
		void                          receiveShape (const Token &binding, const ResolvedType &declared, const ResolvedType &shape, const TokenSpan &use);
		ExpressionInfo                mutateArray (const MemberCallExpression &call, const ExpressionInfo &receiver, ArrayMutation operation);
		void                          checkConsoleText (const Token &name, const Expression &argument, const ResolvedType &type);
		std::optional<ExpressionInfo> checkFormatCall (const CallExpression &call, const Candidate &function, const Symbol &renderer);
		std::optional<std::string>    constantText (const Expression &source, const ExpressionFacts &facts) const;
		std::optional<ExpressionInfo> textMethodCall (const MemberCallExpression &call, const ExpressionInfo &receiver, const ResultTypes *expected);
		std::optional<ExpressionInfo> numericMethodCall (const MemberCallExpression &call, const ExpressionInfo &receiver, const ResultTypes *expected);
		void checkPositionalArguments (const CallSite &call, const TypeArgumentList *typeArguments, std::size_t minimum, std::size_t maximum) const;
		void checkArgumentNames (const CallSite &call, std::size_t start) const;
		[[noreturn]] void                           checkBuiltinTypeArguments (const CallSite &call, const TypeArgumentList &arguments) const;
		void                                        checkTypeArguments (const TypeArgumentList &arguments) const;
		ResolvedType                                nonReturningNumericReceiver (const CallSite &call) const;
		[[noreturn]] void                           unknownMember (const MemberCallExpression &call, std::string_view receiver) const;
		ExpressionInfo                              memberCall (const MemberCallExpression &call, const ResultTypes *expected);
		ExpressionInfo                              resolveMemberCall (const MemberCallExpression &call, const ResultTypes *expected);
		void                                        rowShape (const Expression &target, const Expression &value, const ResolvedType &incoming);
		void                                        checkValidatorReceiver (const Expression *receiver, const TokenSpan &use) const;
		void                                        enumValue (const EnumFieldDeclaration &field, const Expression &value, const Token *caseName);
		const Expression                           &enumFieldInitializer (const Symbol &field, std::size_t ordinal);
		void                                        checkConstantMetadataReceiver (const Expression &node);
		ConstantValue                               evaluateConstant (const Expression &node, std::optional<RangeOperation> parentRange = {});
		std::optional<ProviderSelection>            textConversion (const ResolvedType &type) const;
		bool                                        formatterMayRun (const Expression &receiver, const ResolvedType &type, bool declared);
		void                                        applyTextConversion (const Expression &receiver, ProviderSelection &format);
		bool                                        bindText (const Expression &operand, const ResolvedType &type);
		ExpressionInfo                              providerAccess (const ProviderAccessExpression &node);
		ExpressionInfo                              resolveProvider (const ProviderAccessExpression &node, std::optional<ProviderSelection> &selected);
		const GuardedPayload                       *gp_payload           = nullptr;
		ReceiverPhase                               rp_receiverPhase     = ReceiverPhase::Ready;
		const ParameterDeclaration                 *pd_default           = nullptr;
		const Token                                *t_deferredBinding    = nullptr;
		const Expression                           *heapDestination      = nullptr;
		const Expression                           *heapReturnExpression = nullptr;
		Analyzer                                   &analyzer;
		const Symbol                               &context;
		BodyFacts                                  &bf_facts;
		ExpressionFacts                            *ef_probeConstants = nullptr;

		// Keep the checked operands available during a trial without publishing facts to the program.
		struct ProbeFacts {
			ExpressionFacts   local;
			ExpressionFacts *&active;
			ExpressionFacts  *previous;

			explicit ProbeFacts (BodyChecker &body) : active(body.ef_probeConstants), previous(active) {
				if (!body.record && !active) active = &local;
			}

			~ProbeFacts () {
				active = previous;
			}
		};
		const Substitutions                        &m_arguments;
		DeclarationInfo                            &di_signature;
		const Symbol                               *owner;
		const ResolvedType                         *rt_attachment;
		unsigned                                    u_operatorWidth;
		ResultTypes                                 returns;
		std::vector<std::map<std::string, Binding>> scopes{ 1 };

		struct OperandType {
			ResolvedType type;
			bool         overloaded = false;
			bool         defaulted  = false;
		};

		struct OperandProbe {
			FlowState   before, after;
			OperandType result;
		};

		OperandType probeOperand (const Expression &operand);

		using OperatorProbes           = std::unordered_map<const Expression *, OperandProbe>;
		OperatorProbes *operatorProbes = nullptr;

		struct TestPath {
			Narrowing facts;
			bool      reachable = false;
		};

		struct TestPaths {
			TestPath yes, no;
		};

		struct TypedPlace {
			StoragePlace place;
			ResolvedType type;
		};

		const LoopTarget             *lt_loop    = nullptr;
		WriteEffects                 *we_capture = nullptr;
		std::shared_ptr<WriteEffects> we_deferred;
		const Expression             *e_test = nullptr;
		TestPaths                     tp_test;
		static void                   intersect (Narrowing &facts, const Narrowing &other);
		static void                   join (std::optional<Narrowing> &facts, const Narrowing &other);
		static void                   mergeExits (Exits &target, const Exits &source);
		void                                       invalidate (const StoragePlace &place);
		void                                       invalidateReceiver (const ReceiverWrite &write);
		[[nodiscard]] bool                         receiverMayChange (const ReceiverWrite &write, const StoragePlace &proof) const;
		[[nodiscard]] std::optional<ReceiverWrite> arrayWrite (const StoragePlace &place, const MemberCallExpression &call, ArrayMutation operation) const;
		[[nodiscard]] bool            sharedPlace (const StoragePlace &place) const;
		[[nodiscard]] bool            couldBorrowField (const StoragePlace &place) const;
		[[nodiscard]] bool            replacesBorrowedStorage (const StoragePlace &write, const StoragePlace &proof) const;
		[[nodiscard]] bool            heapSlotsMayAlias (const Token *left, const Token *right) const;
		[[nodiscard]] BorrowTarget    aggregateTarget (const StoragePlace &place) const;
		void                          forgetShared (bool indexedOnly = false, bool writesBorrowedFields = true);
		void                          mutatingReceiver (const Expression &receiver, const ResolvedType &type);
		void                          invalidateShared (bool writesBorrowedFields = true);
		void                          forgetMutableMetadata (Narrowing &facts) const;
		void                          applyWrites (const Binding &binding);
		[[nodiscard]] const Binding  *storageBinding (const Token *root) const;
		[[nodiscard]] BorrowTarget    knownPointerTarget (StoragePlace place) const;
		void                          recordPointerValue (StoragePlace place, const ResolvedType &type, const PointerBorrow &borrow);
		std::optional<std::size_t>    borrowSource (const ExpressionInfo &value, const ResolvedType &type, const TokenSpan &use) const;
		void                          collectBorrowWrite (WriteEffects &writes, const ResolvedType &type, const BorrowTarget &target) const;
		[[nodiscard]] bool            collectArgumentWrites (WriteEffects &writes, ResolvedType parameter, bool mutableParameter, BorrowTarget target) const;
		void                          invalidateBorrows (const WriteEffects &writes);
		void                          writeBorrowedSlot (const ResolvedType &type, const BorrowTarget &target);
		[[nodiscard]] bool            borrowMayChange (const BorrowWrite &write, const StoragePlace &proof) const;
		[[nodiscard]] bool            writesPlace (const WriteEffects &writes, const StoragePlace &place) const;
		void                          noteBorrowedName (const Expression &source);

		struct SourceFlow {
			// The write walk visits all source. These paths describe which statements can reach a post-test loop's next iteration.
			bool                     fallsThrough = true, breaks = false, continues = false;
			std::optional<bool>      truth = {};
			[[nodiscard]] SourceFlow then (SourceFlow next) const;
			[[nodiscard]] SourceFlow either (const SourceFlow &other) const;
		};

		SourceFlow                          collectWrites (const Expression &node, WriteEffects &writes);
		SourceFlow                          collectWrites (const std::vector<StatementPtr> &statements, WriteEffects &writes);
		SourceFlow                          collectRepeatedWrites (const LoopStatement &node, WriteEffects &writes, bool *canRepeat = nullptr);
		std::shared_ptr<const WriteEffects> deferredPresenceWrites (const FunctionBlockExpression &node);
		Narrowing                           loopPresence (const LoopStatement &node, bool &canRepeat);

		void        setPresence (const StoragePlace &place, const ResolvedType &declared, const std::optional<ResolvedType> &value);
		void        assumePresent (const Expression &source, bool guarded = false);
		static void forgetPresence (Narrowing &facts, const StoragePlace &place);

		[[nodiscard]] bool                      constantIndexOperand (const Expression &node, const ExpressionFacts *facts) const;
		[[nodiscard]] PlaceSegment              indexSegment (const Expression &index) const;
		[[nodiscard]] std::optional<TypedPlace> locate (const Expression &expression, bool captured = false) const;
		[[nodiscard]] ResolvedType              readType (const StoragePlace &place, const ResolvedType &declared) const;

		struct ReceiverProof {
			StoragePlace place;
			TokenSpan    span;
		};

		using ReceiverProofs = std::vector<ReceiverProof>;
		[[nodiscard]] ReceiverProofs receiverProofs (const Expression *receiver, bool forWrite = false) const;
		void                         requireReceiverProofs (const ReceiverProofs &proofs,
		                                                    const char           *message = "Receiver storage must remain present after evaluating the arguments") const;
		void                         narrowRead (ExpressionInfo &value, const StoragePlace &place) const;
		TestPaths                    test (const Expression &node);
		ExpressionInfo               testOperand (const Expression &node);
		TestPaths                    splitTest (const Expression &node, const ExpressionInfo &result);
		bool                         checkStatement (const Statement &node);
		void                         finishStatement (const Statement &node, bool fallsThrough, const Exits &incoming);
		void                         typeBody ();
		void                         resolveCallName (const CallExpression &call, const QualifiedScope *module = nullptr);
		void                         resolveNames (const Expression &node);
		void                         resolveNames (const FunctionBody &body);
		void                         resolveNames (const std::vector<StatementPtr> &statements);
		void                         resolveNames (const Statement &node);
		void                         leaveScope ();

		FlowState    fs_flow;
		bool         record                = true;
		bool         b_inferenceDefaults   = false;
		NumericCheck numericCheck          = NumericCheck::Ordinary;
		bool         b_constraintCandidate = false;

		bool checkBinding (const BindingDeclaration &declaration);
		bool checkBindingGroup (const BindingGroupDeclaration &group);
		bool containsNullability (const ResolvedType &type) const;
		void checkInferredBinding (const ResolvedType &type, const TokenSpan &span) const;
		void collectConstraintOperands (const Expression &operand, std::vector<const Expression *> &constants, bool &dependent) const;
		void checkBindingConstraint (const BindingDeclaration &declaration, const std::optional<ResolvedType> &type) const;
		void checkConstraintWrite (const Token &write, const Token &declaration, const NumericConstant &value, const TokenSpan &span);

		[[nodiscard]] const Binding *local (const std::string &name) const;
		Binding                     &bind (const Token &name, std::optional<ResolvedType> type, bool mutableBinding, bool deferred = false);
		void                         bindDeferred (const Token &name, std::optional<ResolvedType> type, bool mutableBinding, DeferredBinding result,
		                                           const std::shared_ptr<const WriteEffects> &presenceWrites);
		void                         checkBindingName (const Token &name) const;
		void                         checkDefaultName (const Token &name) const;
		bool                         readOnlyDefaultRoot (const Expression &node) const;
		[[nodiscard]] ResolvedType   selfType () const;
		void                         checkExtentBindings (const TypeReference &reference) const;
		ResolvedType                 bodyType (const TypeReference &reference, bool allowOpen = false) const;
		const BodyFacts             &openFacts () const;
		std::optional<ResolvedType>  receiverClassBound (const Expression &receiver, const ResolvedType &actual) const;
		[[nodiscard]] bool           hasInstance () const;
		void                         checkFieldRead (const Symbol &field, const Token &use) const;
		void                         checkFieldWrite (const ExpressionInfo &target, const TokenSpan &span, bool writesStorage = true) const;
		ResolvedType                 recordSelf (const Expression &node) const;
		ExpressionInfo               call (const CallExpression &node, const ResultTypes *expected);
		ExpressionInfo               callOverloads (const CallExpression &node, const std::vector<Candidate> &group, const ResultTypes *expected);
		ExpressionInfo               callLocal (const CallExpression &node, const Binding &binding);
		std::vector<Candidate>       callCandidates (const CallExpression &node, const QualifiedScope *module = nullptr) const;
		static bool                  isSelfReference (const Expression &node);
		ExpressionInfo               create (const ClassCreationExpression &node);
		ExpressionInfo               cast (const CastExpression &node);
		bool                         yieldsRange (const Expression &source, const ResolvedType &range) const;
		bool                         loop (const LoopStatement &node);
		ExpressionInfo expression (const Expression &node, const ResultTypes *expected = nullptr, bool discard = false, std::optional<FloatContext> floats = {},
		                           const ResolvedType *broadcast = nullptr, bool allowPointer = false);
		[[nodiscard]] BodyChecker makeProbe (ExpressionFacts *constants) const;
		BodyChecker              &onPath (bool reachable, std::optional<BodyChecker> &unreachable);
		const AddressableStorage &requireReference (const ExpressionInfo &value, const ResolvedType &target, bool writable, const TokenSpan &span);
		void                      recordBorrow (const AddressableStorage &storage, bool writable);
		void                      fieldStorage (ExpressionInfo &field, const Receiver *receiver = nullptr) const;
		ExpressionInfo            checkArgument (const Expression &argument, const ResolvedType &parameter, bool contextual, bool writable = true);
		bool checkArguments (const std::vector<CallArgument> &arguments, const CallMatch &match, const std::vector<ArgumentProbe> &probes, bool contextual,
		                     std::vector<PointerBorrow> *borrows = nullptr);
		static void mergeElementHint (std::optional<ResolvedType> &common, const std::optional<ResolvedType> &next, const TokenSpan &use, Code code);
		std::optional<ResolvedType>   arrayElementHint (const ArrayLiteral &literal, FloatContext floats, bool &defaulted);
		ExpressionInfo                arrayLiteral (const ArrayLiteral &literal, const ResolvedType *hint, FloatContext floats);
		ExpressionInfo                structLiteral (const StructLiteral &literal, const ResolvedType *hint);
		ExpressionInfo                indexExpression (const IndexExpression &subscript);
		ExpressionInfo                infer (const Expression &node, const ResultTypes *expected, bool discard, FloatContext floats);
		std::optional<ResolvedType>   scalar (const Expression &node, const ResolvedType *expected = nullptr, const std::optional<FloatContext> &floats = {},
		                                      bool allowPointer = false);
		ExpressionInfo                scalarInfo (const Expression &node, const ResolvedType *expected = nullptr, std::optional<FloatContext> floats = {},
		                                          bool allowPointer = false);
		std::optional<ResolvedType>   numericPeer (const Expression &node, std::optional<ResolvedType> &integerPeer, std::optional<ResolvedType> &fallback);
		std::optional<ResolvedType>   elementHint (const Expression &node, FloatContext floats, std::optional<ResolvedType> *fallback = nullptr);
		static bool                   hasEqualityHint (const Expression &node);
		std::optional<ResolvedType>   comparisonHint (const Expression &node, bool defaultLiterals = false,
		                                              std::optional<ResolvedType> *fallback = nullptr) const;
		ExpressionInfo                arrayLiteralComparison (const BinaryExpression &node, const ArrayLiteral *left, const ArrayLiteral *right);
		bool                          suppliesFloatingContext (const ResolvedType &type) const;
		ResolvedType                  rangeType (const ResolvedType &endpoint, const TokenSpan &where) const;
		std::optional<RangeOperation> rangeComparison (const BinaryExpression &node, const ResolvedType &left, const ResolvedType &right) const;
		std::optional<ResolvedType>   rangeEndpointHint (const BinaryExpression &range, bool *defaulted = nullptr) const;
		void                          checkFiniteRangeBound (const Expression &bound, const ResolvedType &type, Code code) const;
		std::optional<ResolvedType>   checkRangeBounds (const BinaryExpression &node, const ResolvedType *endpoint, Code code);
		ExpressionInfo                rangeValue (const BinaryExpression &node, const ResolvedType *endpoint, Code code);
		const BinaryExpression       *rangeLiteral (const Expression &source, std::optional<ResolvedType> &hint) const;
		ExpressionInfo                literalRangeMembership (const BinaryExpression &node, const BinaryExpression &bounds, const Expression &member,
		                                                      std::optional<ResolvedType> hint);
		std::optional<ExpressionInfo> contextualRangeComparison (const BinaryExpression &node);
		void require (const ResultTypes &actual, const ResultTypes &expected, const TokenSpan &span, Code code = Code::TypeMismatch) const;
		void requireStoredValue (const ResolvedType &expected, const ResolvedType &actual, const TokenSpan &span, Code code) const;
		bool expect (const Expression &node, const ResolvedType &type);
		bool checkReturn (const Expression &node);
		void checkHeapReturn (const Expression &node, const ExpressionInfo &value);
		void checkReturnContext (const ReturnStatement &statement) const;
		enum class NameUse { Value, Assignment, Lexical };
		ExpressionInfo                constant (const Symbol &symbol, const Token &use);
		ExpressionInfo                name (const Token &token, NameUse use = NameUse::Value);
		ExpressionInfo                declaredValue (const Token &token, NameUse use, const Candidates &candidates);
		Candidate                     lexicalFunction (const Symbol &function) const;
		ExpressionInfo                functionValue (const Token &name, const Candidate &function, std::size_t count);
		bool                          hasValueName (const Token &name) const;
		std::optional<QualifiedScope> scopeNamed (const std::vector<Token> &path) const;
		std::optional<QualifiedScope> scopeReceiver (const Expression &node) const;
		std::optional<ResolvedType>   receiverType (const Expression &node, bool forConstruction = false) const;
		std::optional<Receiver>       receiver (const Expression &node);
		ExpressionInfo                field (const FieldAccessExpression &node);
		const Symbol                 *qualifiedTestState (const TypeCheckExpression &test) const;
		std::optional<Candidate>      stateTarget (const ResolvedType &receiver, const Token &name, const Expression &operand, bool allowType = false,
		                                           const Symbol *definition = nullptr) const;
		std::optional<Candidate>      findStateTarget (const ResolvedType &receiver, const Token &name, const Expression &operand,
		                                               const Symbol *definition = nullptr) const;
		std::optional<Candidate>      initialStateTest (const TypeCheckExpression &test, const Token *state, const Symbol *definition = nullptr) const;
		std::optional<ResolvedType>   stateCallReceiver (const ScopedCallExpression &call, const Symbol *&qualifier);
		ExpressionInfo                stateCall (const ScopedCallExpression &call, const ResultTypes *expected);
		bool                          statePayload (const ExpressionPtr &payload, const ResolvedType &required, const TokenSpan &span, const Token &state);
		ExpressionInfo                enterState (const Candidate &state, const ExpressionPtr &payload, const TokenSpan &span);
		ExpressionInfo                stateTransition (const StateTransitionExpression &node);
		ExpressionInfo                typeCheck (const TypeCheckExpression &node);
		ExpressionInfo binary (const BinaryExpression &node, const ResolvedType *expected, const FloatContext &floats, bool allowContexts = true);
		ExpressionInfo builtinBinary (const BinaryExpression &node, const ResolvedType *expected, FloatContext floats);
		ExpressionInfo logical (const BinaryExpression &node, const std::optional<Candidate> &leftContext = {},
		                        const std::optional<Candidate> &rightContext = {});
		ExpressionInfo elvis (const ElvisExpression &node, const ResolvedType *expected, FloatContext floats, const std::optional<Candidate> &leftContext = {},
		                      const std::optional<Candidate> &rightContext = {});
		std::optional<ExpressionInfo> binaryOperator (const BinaryExpression &node, const ResolvedType *expected, bool allowContexts,
		                                              const FloatContext &floats);
		std::optional<ExpressionInfo> applyBinaryOperator (const BinaryExpression &node, const ResolvedType &rtLeft, const ResolvedType &rtRight,
		                                                   const ResolvedType *expected, bool allowContexts, const FloatContext &floats);
		ExpressionInfo                equality (const BinaryExpression &node, const ResolvedType &left, const ResolvedType &right);
		std::optional<Candidate>      selectOperator (const BinaryExpression &node, const Token &op, const ResolvedType &left, const ResolvedType &right,
		                                              bool &rightReceiver, bool contextual = false, const Symbol **unmatched = nullptr) const;
		std::optional<Candidate>      selectContext (const Token &op, const ResolvedType &receiver, const ResolvedType &peer, bool typeTarget = false) const;
		ExpressionInfo callOperator (const Candidate &candidate, const Expression &receiver, const ResolvedType &type, const Token &op, const TokenSpan &span,
		                             const ExpressionPtr &peer = {}, const ResolvedType *peerType = nullptr);
		[[nodiscard]] CallSelection selectCall (const Token &name, const TokenSpan &span, const std::vector<CallArgument> &arguments,
		                                        const std::vector<Candidate> &group, const TypeArgumentList *typeArguments, const ResultTypes *knownArguments,
		                                        const ResultTypes *expected) const;
		ExpressionInfo bindCall (const Token &name, const TokenSpan &span, const std::vector<CallArgument> &arguments, const std::vector<Candidate> &group,
		                         const TypeArgumentList *typeArguments = nullptr, const ResultTypes *knownArguments = nullptr,
		                         const ReceiverProofs &proofs = {}, const ResultTypes *expected = nullptr);
		ExpressionInfo invoke (const Token &name, const TokenSpan &span, const std::vector<CallArgument> &arguments, const std::vector<Candidate> &group,
		                       const TypeArgumentList *typeArguments = nullptr, const ResultTypes *knownArguments = nullptr,
		                       const Expression *storedReceiver = nullptr, const ResultTypes *expected = nullptr);
		[[nodiscard]] std::vector<Candidate> methodCandidates (const MemberCallExpression &site, const ResolvedType &receiver) const;

		struct ConditionalResult;
		ExpressionInfo condition (const IfExpression &node, const ResultTypes *expected, bool discard, FloatContext floats, const ResolvedType *broadcast,
		                          bool allowPointer);
		ExpressionInfo block (const std::vector<StatementPtr> &statements, const ResultTypes *expected = nullptr, bool value = false,
		                      const std::optional<FloatContext> &floats = {}, const ResolvedType *broadcast = nullptr, bool allowPointer = false);
		bool           statement (const Statement &node);

		bool                         checkAssignment (const AssignmentStatement &assignment);
		bool                         checkUpdate (const UpdateStatement &update);
		[[nodiscard]] const Binding *assignmentBinding (const Token &target) const;
		void                         assignmentTarget (const Token &target);
		void assign (const Token &name, const std::optional<ResolvedType> &value, const Expression *source = nullptr, std::size_t slot = 0,
		             const std::optional<ResolvedType> &represented = {});
		bool receive (const std::vector<ReceivingTarget> &targets, const Expression &producer, const std::vector<TypeReference> *annotations,
		              bool mutableBinding = false);
		void writable (const Expression &target);
		std::optional<ExpressionInfo> updateOperator (const Statement &statement, const ResolvedType &receiver, const Token &op, const ExpressionPtr &rhs);
		bool writeStorage (const Statement &statement, const ExpressionPtr &target, const ExpressionInfo &selected, const Token &op, const ExpressionPtr &rhs,
		                   const ExpressionPtr &compound);
		bool writeMember (const Statement &statement, const ExpressionPtr &target, const Token &op, const ExpressionPtr &rhs, const ExpressionPtr &compound);
		static void checkPointerStore (const std::vector<StorageRegion> &destination, const std::vector<StorageRegion> &source, const Expression &value);

		void checkBody (const FunctionBody &body);
		void remember (const Token &use, const Token &declaration) const;
	};

}
