// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <backend/array_lifetimes.hpp>
#include <backend/builtin_lowering.hpp>
#include <backend/function_abi.hpp>
#include <backend/range_value.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/value_types.hpp>

#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ast/expr/expression.hpp>
#include <ast/stmt/statement.hpp>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth {
	struct ArrayLiteral;
	struct AssignmentStatement;
	struct BinaryExpression;
	struct BindingDeclaration;
	struct CallArgument;
	struct CallExpression;
	struct CallSite;
	struct ClassCreationExpression;
	struct ClassDeclaration;
	struct DoWhileStatement;
	struct ElvisExpression;
	struct FieldAccessExpression;
	struct FieldWriteStatement;
	struct ForStatement;
	struct FunctionBody;
	struct GuardedAccessExpression;
	struct GuardedReceiver;
	struct IfExpression;
	struct IndexExpression;
	struct LoopBody;
	struct LoopStatement;
	struct LoopTarget;
	struct MemberCallExpression;
	struct ProviderAccessExpression;
	struct ReceivingTarget;
	struct StructLiteral;
	struct WhileStatement;
}

namespace backend::detail {

	struct ResultExit {
		ResultView                types;
		LLVMBasicBlockRef         block;
		LLVMValueRef              phi;
		std::vector<LLVMValueRef> buffers;
		ArrayLifetimes::Mark      scope;
	};

	enum class ValueStorage { Direct, ReadOnlySlot, MutableSlot };
	// A borrowed receiver must keep its address throughout a call. A write can reload a growable cell by index.
	enum class AddressUse { Read, ReadOnly, Write, Borrow, StorageBorrow, RepeatedFixedBorrow };

	struct ArrayAccess {
		AddressUse use;
		// An immediate buffer read only lends storage that stays valid through subscript evaluation.
		bool immediateRead = false;
	};

	struct ObjectAccess {
		LLVMValueRef handle     = nullptr;
		bool         directSelf = false;
		// A borrowed struct forwards its owner's access mode, including any array receiver checks.
		LLVMValueRef permission = nullptr;
		// An explicit element borrow carries the buffer key and generation across direct calls.
		LLVMValueRef arrayBorrow = nullptr;

		bool guarded () const {
			return permission || arrayBorrow;
		}
	};

	struct SlotAddress {
		LLVMValueRef operand;
		LLVMValueRef witness = nullptr;
	};

	using ReloadSlot = std::function<SlotAddress()>;

	struct ArrayAddress {
		LLVMValueRef operand;
		ObjectAccess owner  = {};
		ReloadSlot   reload = {};
		// Checked coordinates used to retain distinct fixed-array borrows at a repeated capture site.
		std::vector<ArrayDimension> borrowDimensions = {};
	};

	struct LoweredValue {
		LLVMValueRef               operand;
		const cloth::ResolvedType &type;
		ValueStorage               storage;
		StoragePlace               place   = StoragePlace::Slot;
		LLVMValueRef               witness = nullptr;
		ObjectAccess               owner   = {};
		// A subobject of a growable cell resolves its saved coordinates again after user code runs.
		ReloadSlot reload = {};
		// Retain the original borrow when a caller-owned reference is forwarded.
		LLVMValueRef borrow = nullptr;
		// Address of the original binding's typed range, or null for an unrestricted slot.
		LLVMValueRef constraint    = nullptr;
		LLVMValueRef heapOwnerSlot = nullptr;

		SlotAddress address () const {
			return reload ? reload() : SlotAddress{ .operand = operand, .witness = witness };
		}
	};

	struct SelectedField {
		LoweredValue                value;
		std::vector<ArrayDimension> borrowDimensions = {};
	};

	// A projection can change the operand type before the checked binary operation.
	struct OperatorOperand {
		LLVMValueRef        value;
		cloth::ResolvedType type;
	};

	struct ArrayBuffer {
		LLVMValueRef address;
		LLVMValueRef present;
		LLVMValueRef length;
		LLVMValueRef descriptor = nullptr;
	};

	struct LoopBlocks {
		LLVMBasicBlockRef    continuation;
		LLVMBasicBlockRef    exit;
		ArrayLifetimes::Mark owners{};
	};

	// One checked function body borrows the module builder and tracks its own locals, exits, and array lifetimes.
	class FunctionLowering {
	public:
		FunctionLowering (ModuleFunctions &functions, LLVMBuilderRef builder, const FunctionBodyToEmit &body);
		// Saved address calculations capture this instance and its per-function state.
		FunctionLowering (const FunctionLowering &)           = delete;
		FunctionLowering &operator=(const FunctionLowering &) = delete;
		void              lowerFunction (const FunctionBodyToEmit &body);

	private:
		void                         lowerBody (const cloth::FunctionBody &body);
		const cloth::StateSelection &stateSelection (const cloth::Symbol &symbol, const cloth::ResolvedType &host) const;
		void                         enterState (LLVMValueRef self, const cloth::StateSelection &state, const cloth::Expression *payload);
		std::vector<LLVMValueRef>    lowerValues (const cloth::Expression &expression, ResultView destinations);
		void receive (const cloth::Statement &statement, const std::vector<cloth::ReceivingTarget> &targets, const cloth::Expression &producer,
		              std::optional<bool> mutableBinding);
		void lowerStatement (const cloth::Statement &statement);
		void initializeClass (const cloth::ClassDeclaration &decl);
		void lowerStatementBody (const cloth::Statement &statement);
		void lowerLibraryIntrinsic (cloth::LibraryIntrinsic intrinsic, LLVMValueRef function);

		void              lowerStatements (const std::vector<cloth::StatementPtr> &statements, const ResultExit *tail = nullptr, bool returnTail = false);
		ResultExit        makeResultExit (ResultView types, LLVMBasicBlockRef block);
		void              yieldResults (const ResultExit &exit, std::span<LLVMValueRef> values) const;
		LLVMValueRef      lowerDeferred (const cloth::DeferredBinding &binding, const cloth::ResolvedType *view);
		void              lowerReturn (const cloth::Expression *expression);
		LLVMValueRef      lowerIf (const cloth::IfExpression &conditional, bool fallsThrough, ResultView types, bool returnTail = false);
		void              lowerWhile (const cloth::WhileStatement &loop);
		void              lowerDoWhile (const cloth::DoWhileStatement &loop);
		void              lowerFor (const cloth::ForStatement &loop);
		RangeValue        lowerRange (const cloth::Expression &expression, const cloth::ResolvedType &type, LLVMValueRef evaluated = nullptr);
		RangeValue        lowerRangeBounds (const cloth::BinaryExpression &range, const cloth::ResolvedType &type);
		void              lowerRangeLoop (const cloth::ForStatement &loop, RangeValue range, const cloth::ResolvedType &type);
		void              lowerLoopBody (const cloth::LoopStatement &loop, const cloth::LoopBody &body, LoopBlocks blocks);
		LLVMBasicBlockRef appendBlock (const char *name) const;
		LLVMBasicBlockRef branchToNewBlock (const char *name) const;
		LLVMBasicBlockRef loopExit (const cloth::LoopStatement &loop) const;
		LLVMBasicBlockRef loopContinuation (const cloth::LoopStatement &loop, const cloth::LoopBody &body, const char *name) const;
		void              branchOnLoopCondition (LLVMValueRef predicate, LLVMBasicBlockRef body, LLVMBasicBlockRef exit) const;
		void              branchOrUnreachable (LLVMBasicBlockRef target) const;
		LLVMValueRef      lowerGuardedAccess (const cloth::GuardedAccessExpression &access, const cloth::ResolvedType *result);
		LLVMValueRef      lowerNullableFallback (const cloth::ElvisExpression &expression, const cloth::ResolvedType &result);
		LLVMValueRef      lowerLogical (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);

		LLVMValueRef memberReceiver (const cloth::Expression &source, LLVMValueRef evaluated = nullptr);
		bool         valueReceiver (const cloth::ResolvedType &type) const;
		LLVMValueRef packStructReceiver (LLVMValueRef address, const ObjectAccess &owner) const;
		void         checkMemberReceiver (LLVMValueRef self, const cloth::ResolvedType &type, bool directSelf, bool check) const;
		LLVMValueRef callMember (const cloth::Symbol &symbol, const cloth::GenericInstance *instance, LLVMValueRef self, std::vector<LLVMValueRef> arguments);
		LLVMValueRef lowerCall (const cloth::CallExpression &call, bool takeHeapResult = false);
		LLVMValueRef lowerFormatCall (const cloth::CallExpression &call, const cloth::ExpressionInfo &info);
		LLVMValueRef lowerArgument (const cloth::Expression &argument, const cloth::ResolvedType &type, bool heapArguments = false);
		std::vector<LLVMValueRef> lowerArguments (const std::vector<cloth::CallArgument> &supplied, const cloth::ExpressionInfo &info,
		                                          LLVMValueRef self = nullptr, bool heapArguments = false);
		LLVMValueRef              lowerObjectCall (const cloth::CallSite &call, const cloth::ExpressionInfo &info, const cloth::Expression *receiver);
		void                      invokeConstructor (const cloth::ExpressionInfo &info, std::vector<LLVMValueRef> arguments, LLVMValueRef self) const;
		bool                      hasTerminatingDefault (const cloth::ExpressionInfo &info) const;
		LLVMValueRef              afterTerminatingDefault (ResultView results, bool heapResult = false) const;
		LLVMValueRef              lowerConstruction (const cloth::ClassCreationExpression &creation, const cloth::ExpressionInfo &info);

		static bool  isBuiltinOperation (const cloth::ExpressionInfo &info);
		LLVMValueRef formatExpression (const cloth::Expression &expression, const cloth::ProviderSelection &format);
		LLVMValueRef formatValue (const cloth::ResolvedType &type, LLVMValueRef value, const cloth::ProviderSelection &format, const cloth::Expression &at,
		                          std::string_view nullText = cloth::toString(cloth::KNull));
		LLVMValueRef lowerProvider (const cloth::ProviderAccessExpression &expr, const cloth::ExpressionInfo &info, const cloth::ProviderSelection &provider);
		LLVMValueRef lowerExpression (const cloth::Expression &expression);
		LLVMValueRef readEnumField (const cloth::Symbol &field, LLVMValueRef tag, const cloth::ResolvedType &view, const cloth::TokenSpan &use);
		LLVMValueRef lowerUntilExit (const std::vector<cloth::ExpressionPtr> &elements);
		LLVMValueRef lowerStructLiteral (const cloth::StructLiteral &literal, const cloth::ExpressionInfo &info);
		LLVMValueRef lowerAs (const cloth::Expression &expression, const cloth::ResolvedType &destination, LLVMValueRef evaluated = nullptr);
		LLVMValueRef convertValue (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination, const cloth::Expression &at,
		                           const cloth::ExpressionInfo *cast = nullptr);
		LLVMValueRef lowerBinary (const cloth::BinaryExpression &binary, LLVMValueRef left = nullptr);
		LLVMValueRef lowerBuiltinEquality (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);
		LLVMValueRef lowerSelectedBinary (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);
		LLVMValueRef compareValues (OperatorOperand left, OperatorOperand right, cloth::Operator op, const cloth::OperatorSelection *selection, bool negate,
		                            const cloth::Expression &at, bool directLeft = false, bool directRight = false, LLVMValueRef structReceiver = nullptr);
		LLVMValueRef compareReferences (const OperatorOperand &left, const OperatorOperand &right, cloth::Operator op, bool directLeft, bool directRight) const;
		LLVMValueRef lowerUnaryOperator (const cloth::Expression &operand, const cloth::ExpressionInfo &info);
		LLVMValueRef lowerUnaryOperator (const cloth::Expression &source, const cloth::OperatorSelection &selection, LLVMValueRef evaluated, bool check);
		LLVMValueRef rangeContains (const RangeValue &range, LLVMValueRef value, const cloth::ResolvedType &type) const;
		LLVMValueRef lowerRangeComparison (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);
		const cloth::ResolvedType &contextOperandType (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context) const;
		LLVMValueRef lowerContextOperand (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context, LLVMValueRef evaluated,
		                                  bool check);
		LLVMValueRef               lowerContextAs (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context, bool check,
		                                           const cloth::ResolvedType &destination);
		LLVMValueRef handleOrZero (LLVMValueRef value, const cloth::ResolvedType &type) const;
		void         validateReference (LLVMValueRef value, const cloth::ResolvedType &type, bool directSelf) const;
		LLVMValueRef equalObjects (const ObjectAccess &left, const ObjectAccess &right, bool nullable, bool check) const;
		LLVMValueRef equalNumbers (const ObjectAccess &left, const ObjectAccess &right) const;
		LLVMValueRef numberIs (const ObjectAccess &value, const cloth::ResolvedType &target) const;
		LLVMValueRef constrainBox (LLVMValueRef boxed, const cloth::Token *binding, const cloth::ResolvedType &primitive,
		                           const cloth::ResolvedType &destination);

		const LoweredValue          *findLocal (const cloth::Token *declaration) const;
		const LoweredValue          *namedLocal (const cloth::Expression &expression) const;
		AddressUse                   arrayReadSlot (const cloth::Expression &index) const;
		LLVMValueRef                 readValue (const LoweredValue &value, const cloth::ResolvedType &view) const;
		LoweredValue                 selfField (const cloth::Symbol &field) const;
		std::optional<LoweredValue>  structPlace (const cloth::Expression &source);
		LLVMValueRef                 storageAddress (const cloth::Expression &source);
		LLVMValueRef                 fixedBorrowRecord (const cloth::BorrowTarget &target, std::span<const ArrayDimension> dimensions);
		LoweredValue                 borrowedSlot (LLVMValueRef borrow, const cloth::ResolvedType &type, bool writable) const;
		std::optional<LoweredValue>  indirectSlot (const cloth::Expression &source);
		const LoweredValue          &bindReference (const cloth::Token &name, LLVMValueRef address, bool writable);
		void                         checkOwner (ObjectAccess owner) const;
		LLVMValueRef                 storeInEntrySlot (LLVMValueRef value) const;
		const LoweredValue          &bindLocal (const cloth::Token &name, const cloth::ResolvedType &type, LLVMValueRef value, bool isMutable);
		std::optional<LoweredValue>  writableAggregate (const cloth::Expression &source);
		std::optional<SelectedField> lowerField (const cloth::FieldAccessExpression &field, std::optional<AddressUse> addressUse = std::nullopt);
		LLVMValueRef localSlot (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind = ArrayLifetimes::Kind::Temporary);
		LLVMValueRef snapshot (const cloth::ResolvedType &type, LLVMValueRef value);
		LLVMValueRef adoptResults (LLVMValueRef value, ResultView types);
		LLVMValueRef adoptText (LLVMValueRef value);
		std::optional<ArrayAddress> tryArrayAddress (const cloth::Expression &array, ArrayAccess access);
		std::optional<ArrayAddress> tryIndexAddress (const cloth::IndexExpression &index, ArrayAccess access);
		std::optional<ArrayAddress>  borrowArrayReceiver (const cloth::Expression &base, std::span<const cloth::IndexExpression *const> path);
		std::optional<ArrayAddress>  fixedElementAddress (ArrayAddress array, LLVMTypeRef type, const cloth::IndexExpression &index, ArrayAccess access);
		LLVMValueRef                objectData (ObjectAccess access) const;
		LoweredValue                objectField (const cloth::Symbol &field, const ObjectAccess &access, const cloth::ResolvedType *receiver = nullptr) const;
		void                        validateWrite (const ObjectAccess &owner) const;
		void                        lowerBinding (const cloth::BindingDeclaration &binding);
		HeapCell     lowerHeapCell (const cloth::Expression &initializer, const cloth::ResolvedType &type, const cloth::Token *binding = nullptr);
		void         bindHeapCell (const cloth::Token &name, const cloth::ResolvedType &type, const HeapCell &cell, bool writable, LLVMValueRef release,
		                           bool mayConsume);
		LLVMValueRef bindingBounds (const cloth::Token &name, const cloth::ResolvedType &type) const;
		void         guardBindingConstraint (const cloth::Token &write, LLVMValueRef value);
		void         guardConstraintRange (const RangeValue &range, LLVMValueRef value, const cloth::ResolvedType &type);
		void         lowerAssignment (const cloth::AssignmentStatement &assignment);
		bool         lowerRectangularWrite (const cloth::IndexExpression &target, cloth::Operator op, const cloth::Expression *value,
		                                    const cloth::BinaryExpression *compound);
		LLVMValueRef rowAddress (const LoweredValue &root, std::span<const LLVMValueRef> offsets);
		const cloth::Expression &indexRoot (const cloth::Expression &expression, std::vector<const cloth::IndexExpression *> &path) const;
		LLVMValueRef rowOffsets (const LoweredValue &root, const std::vector<const cloth::IndexExpression *> &path, std::vector<LLVMValueRef> &offsets);
		void         lowerElementAssignment (const cloth::IndexExpression &target, cloth::Operator op, const cloth::Expression *value,
		                                     const cloth::BinaryExpression *compound);
		void         lowerGrowableElementAssignment (const LoweredValue &array, const cloth::IndexExpression &target, cloth::Operator op,
		                                             const cloth::Expression *value, const cloth::BinaryExpression *compound);
		void         lowerFieldWrite (const cloth::FieldWriteStatement &write);
		LLVMValueRef lowerIndexed (const cloth::IndexExpression &index, const cloth::IndexedAccess &access, const cloth::ExpressionInfo &info,
		                           const cloth::Token *writeOp = nullptr, const cloth::Expression *right = nullptr,
		                           const cloth::BinaryExpression *compound = nullptr);
		void lowerSelectedUpdate (const cloth::Expression &target, LLVMValueRef receiver, const cloth::Expression *right, const cloth::ExpressionInfo &info);
		void storeExpression (const LoweredValue &target, const cloth::Expression &value, const cloth::Token *write = nullptr);
		void storeValue (const LoweredValue &target, LLVMValueRef value, const cloth::Token *write = nullptr);
		void storeCompound (const LoweredValue &target, const cloth::BinaryExpression &compound);
		void lowerUpdate (const LoweredValue &target, const cloth::Expression &read, cloth::Operator op, const cloth::Token *write = nullptr);
		LoweredValue mutableTarget (const cloth::Statement &write, const cloth::Token &name) const;

		LLVMValueRef lowerArrayLiteral (const cloth::ArrayLiteral &literal, const cloth::ExpressionInfo &info);
		LLVMValueRef convertRectangular (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination);
		ArrayBuffer  lowerArrayBuffer (const cloth::Expression &operand, AddressUse use, bool needCells = true, const OperatorOperand *captured = nullptr);
		LLVMValueRef tryLowerArrayEquality (const cloth::BinaryExpression &binary, LLVMValueRef left, const cloth::ResolvedType &leftType,
		                                    const cloth::ResolvedType &rightType);
		LLVMValueRef equalArrayBuffers (const cloth::ResolvedType &type, const ArrayBuffer &left, const ArrayBuffer &right, bool checkPresence,
		                                const cloth::ExpressionInfo &info, const cloth::BinaryExpression &at);
		LLVMValueRef lowerIndex (const cloth::IndexExpression &index, const cloth::ExpressionInfo &info);
		LLVMValueRef lowerGrowableIndex (const cloth::IndexExpression &index, const cloth::ResolvedType &element, const cloth::ResolvedType &view);
		LLVMValueRef lowerArrayMutation (const cloth::MemberCallExpression &call, cloth::ArrayMutation operation);
		void         assignArray (LLVMValueRef slot, const cloth::ResolvedType &type, LLVMValueRef value, LLVMValueRef witness = nullptr) const;
		LLVMValueRef allocateArrayOwner (const cloth::ResolvedType &type, ArrayLifetimes::Kind kind);
		LLVMValueRef ownArray (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind);
		LLVMValueRef lowerArrayOffset (const cloth::Expression &index, LLVMTypeRef arrayType);
		LLVMValueRef arrayElementAddress (LLVMTypeRef arrayType, LLVMValueRef slot, LLVMValueRef offset) const;

		using FixedBorrowKey = std::pair<LLVMValueRef, std::vector<cloth::PlaceSegment>>;

		ModuleFunctions                                                 &mf_functions;
		LLVMBuilderRef                                                   ir_builder;
		const cloth::DeclarationInfo                                    &di_function;
		cloth::ResolvedType                                              rt_self;
		const cloth::BodyFacts                                          &bf_body;
		ResultView                                                       rv_returns;
		bool                                                             b_heapReturn;
		ResultExit                                                      *re_deferred     = nullptr;
		LLVMValueRef                                                     ir_self         = nullptr;
		LLVMValueRef                                                     ir_statePayload = nullptr;
		cloth::ReceiverChecks                                            rc_write        = {};
		bool                                                             b_siteMayRepeat = false;
		ScalarLowering                                                   sl_scalars;
		BuiltinLowering                                                  bl_builtins;
		ArrayLifetimes                                                   al_arrays;
		LLVMValueRef                                                     ir_heapError = nullptr;
		std::optional<LoweredValue>                                      lv_self;
		std::unordered_map<const cloth::GuardedReceiver *, LoweredValue> m_guardedPlaces;
		std::unordered_map<const cloth::Token *, LoweredValue>           m_locals;
		std::map<FixedBorrowKey, LLVMValueRef>                           m_fixedArrayBorrowRecords;
		std::unordered_map<const cloth::GuardedReceiver *, LLVMValueRef> m_guardedPayloads;
		std::unordered_map<const cloth::LoopTarget *, LoopBlocks>        m_loopBlocks;
	};

}
