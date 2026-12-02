// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/driver/Objects.rst
// See Documentation/compiler/internals/Backend.rst

#include <backend/array_lifetimes.hpp>
#include <backend/backend.hpp>
#include <backend/builtin_lowering.hpp>
#include <backend/c_interop.hpp>
#include <backend/class_objects.hpp>
#include <backend/function_abi.hpp>
#include <backend/growable_array.hpp>
#include <backend/lowered_module.hpp>
#include <backend/nullable_value.hpp>
#include <backend/range_value.hpp>
#include <backend/rectangular_array.hpp>
#include <backend/runtime.hpp>
#include <backend/scalar_lowering.hpp>
#include <backend/string_value.hpp>
#include <backend/value_types.hpp>

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/decl/struct_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/do_while_statement.hpp>
#include <ast/stmt/for_statement.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/stmt/while_statement.hpp>
#include <diagnostics.hpp>
#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Types.h>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/symbol_table.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

namespace backend {
namespace {

using detail::RangeValue;
using detail::StoragePlace;
using detail::ArrayLifetimes;
namespace growable  = detail::growable_array;
namespace rows = detail::rectangular_array;
using Code          = cde::DiagnosticCode;
using Message       = std::unique_ptr<char, decltype(&LLVMDisposeMessage)>;
using TargetMachine = std::unique_ptr<LLVMOpaqueTargetMachine, decltype(&LLVMDisposeTargetMachine)>;
using TargetData    = std::unique_ptr<LLVMOpaqueTargetData, decltype(&LLVMDisposeTargetData)>;
using MemoryBuffer  = std::unique_ptr<LLVMOpaqueMemoryBuffer, decltype(&LLVMDisposeMemoryBuffer)>;

using detail::ModuleFunctions;
using detail::ResultView;

struct ResultExit {
	ResultView                types;
	LLVMBasicBlockRef         block;
	LLVMValueRef              phi;
	std::vector<LLVMValueRef> buffers;
	ArrayLifetimes::Mark      scope;
};

enum class ValueStorage { Direct, ReadOnlySlot, MutableSlot };
// A borrowed receiver must keep its address throughout a call. A write can reload a growable cell by index.
enum class AddressUse { Read, ReadOnly, Write, Borrow };

bool permitsSlot (const ValueStorage storage, const AddressUse use) {
	if (use == AddressUse::ReadOnly) return storage == ValueStorage::ReadOnlySlot;
	if (use == AddressUse::Write || use == AddressUse::Borrow) return storage == ValueStorage::MutableSlot;
	return storage != ValueStorage::Direct;
}

struct ObjectAccess {
	LLVMValueRef handle     = nullptr;
	bool         directSelf = false;
	// A borrowed struct carries the owning object's destructor-access permission from its caller.
	LLVMValueRef permission = nullptr;
};

struct SlotAddress {
	LLVMValueRef operand;
	LLVMValueRef witness = nullptr;
};

using ReloadPointer = std::function<LLVMValueRef()>;

struct LoweredValue {
	LLVMValueRef               operand;
	const cloth::ResolvedType &type;
	ValueStorage               storage;
	StoragePlace               place   = StoragePlace::Slot;
	LLVMValueRef               witness = nullptr;
	ObjectAccess               owner   = {};
	// A subobject of a growable cell resolves its saved coordinates again after user code runs.
	std::function<SlotAddress()> reload = {};

	SlotAddress address () const {
		return reload ? reload() : SlotAddress{ .operand = operand, .witness = witness };
	}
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

class FunctionLowering {
    public:
	FunctionLowering (ModuleFunctions &functions, LLVMBuilderRef builder, const detail::FunctionBodyToEmit &body);
	void lowerFunction (const detail::FunctionBodyToEmit &body);

    private:
	void                         lowerBody (const cloth::FunctionBody &body);
	const cloth::StateSelection &stateSelection (const cloth::Symbol &symbol, const cloth::ResolvedType &host) const;
	void                         enterState (LLVMValueRef self, const cloth::StateSelection &state, const cloth::Expression *payload);

	const LoweredValue         *findLocal (const cloth::Token *declaration) const;
	const LoweredValue         *namedLocal (const cloth::Expression &expression) const;
	AddressUse                  arrayReadSlot (const cloth::Expression &index) const;
	LLVMValueRef                readValue (const LoweredValue &value, const cloth::ResolvedType &view) const;
	LoweredValue                selfField (const cloth::Symbol &field) const;
	std::optional<LoweredValue> structPlace (const cloth::Expression &source);
	LLVMValueRef                memberReceiver (const cloth::Expression &source, LLVMValueRef evaluated = nullptr);
	bool                        valueReceiver (const cloth::ResolvedType &type) const;
	LLVMValueRef                packStructReceiver (LLVMValueRef address, const ObjectAccess &owner) const;
	void                        checkMemberReceiver (LLVMValueRef self, const cloth::ResolvedType &type, bool directSelf, bool check) const;
	void                        checkOwner (ObjectAccess owner) const;
	LLVMValueRef                storeInEntrySlot (LLVMValueRef value) const;
	const LoweredValue         &bindLocal (const cloth::Token &name, const cloth::ResolvedType &type, LLVMValueRef value, bool isMutable);
	std::optional<LoweredValue> writableArray (const cloth::Expression &array);
	std::optional<LoweredValue> lowerField (const cloth::FieldAccessExpression &field, std::optional<AddressUse> addressUse = std::nullopt);

	void                      lowerStatements (const std::vector<cloth::StatementPtr> &statements, const ResultExit *tail = nullptr);
	ResultExit                makeResultExit (ResultView types, LLVMBasicBlockRef block);
	void                      yieldResults (const ResultExit &exit, std::span<LLVMValueRef> values) const;
	std::vector<LLVMValueRef> lowerValues (const cloth::Expression &expression, ResultView destinations);
	LLVMValueRef              formatExpression (const cloth::Expression &expression, const cloth::ProviderSelection &format);
	LLVMValueRef formatValue (const cloth::ResolvedType &type, LLVMValueRef value, const cloth::ProviderSelection &format, const cloth::Expression &at);
	LLVMValueRef lowerProvider (const cloth::ProviderAccessExpression &expr, const cloth::ExpressionInfo &info, const cloth::ProviderSelection &provider);
	LLVMValueRef localSlot (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind = ArrayLifetimes::Kind::Temporary);
	LLVMValueRef snapshot (const cloth::ResolvedType &type, LLVMValueRef value);
	LLVMValueRef adoptResults (LLVMValueRef value, ResultView types);
	LLVMValueRef lowerDeferred (const cloth::DeferredBinding &binding, const cloth::ResolvedType &view);
	void         receive (const cloth::Statement &statement, const std::vector<cloth::ReceivingTarget> &targets, const cloth::Expression &producer,
	                      std::optional<bool> mutableBinding);
	void         lowerStatement (const cloth::Statement &statement);
	void         lowerReturn (const cloth::Expression *expression);
	LLVMValueRef      lowerIf (const cloth::IfExpression &conditional, bool fallsThrough, ResultView types);
	void         lowerWhile (const cloth::WhileStatement &loop);
	void         lowerDoWhile (const cloth::DoWhileStatement &loop);
	void         lowerFor (const cloth::ForStatement &loop);
	RangeValue   lowerRange (const cloth::Expression &expression, const cloth::ResolvedType &type);
	RangeValue   lowerRangeBounds (const cloth::BinaryExpression &range, const cloth::ResolvedType &type);
	void         lowerIntegerRange (const cloth::ForStatement &loop, RangeValue range, const cloth::ResolvedType &type);
	void         lowerLoopBody (const cloth::LoopStatement &loop, const cloth::LoopBody &body, LoopBlocks blocks);
	LLVMBasicBlockRef appendBlock (const char *name) const;
	LLVMBasicBlockRef branchToNewBlock (const char *name) const;
	LLVMBasicBlockRef loopExit (const cloth::LoopStatement &loop) const;
	LLVMBasicBlockRef loopContinuation (const cloth::LoopStatement &loop, const cloth::LoopBody &body, const char *name) const;
	void              branchOnLoopCondition (LLVMValueRef predicate, LLVMBasicBlockRef body, LLVMBasicBlockRef exit) const;
	void              branchOrUnreachable (LLVMBasicBlockRef target) const;

	LLVMValueRef lowerExpression (const cloth::Expression &expression);
	LLVMValueRef lowerUntilExit (const std::vector<cloth::ExpressionPtr> &elements);
	LLVMValueRef lowerArrayLiteral (const cloth::ArrayLiteral &literal, const cloth::ExpressionInfo &info);
	LLVMValueRef convertRectangular (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination);
	ArrayBuffer  lowerArrayBuffer (const cloth::Expression &operand, AddressUse use, bool needCells = true, const OperatorOperand *captured = nullptr);
	LLVMValueRef tryLowerArrayEquality (const cloth::BinaryExpression &binary, LLVMValueRef left, const cloth::ResolvedType &leftType,
	                                    const cloth::ResolvedType &rightType);
	LLVMValueRef equalArrayBuffers (const cloth::ResolvedType &type, const ArrayBuffer &left, const ArrayBuffer &right, bool checkPresence,
	                                const cloth::ExpressionInfo &info, const cloth::Expression &at);
	LLVMValueRef lowerIndex (const cloth::IndexExpression &index, const cloth::ExpressionInfo &info);
	LLVMValueRef lowerGrowableIndex (const cloth::IndexExpression &index, const cloth::ResolvedType &element, const cloth::ResolvedType &view);
	LLVMValueRef lowerArrayMutation (const cloth::MemberCallExpression &call, cloth::ArrayMutation operation);
	void         assignArray (LLVMValueRef slot, const cloth::ResolvedType &type, LLVMValueRef value, LLVMValueRef witness = nullptr) const;
	LLVMValueRef allocateArrayOwner (const cloth::ResolvedType &type, ArrayLifetimes::Kind kind);
	LLVMValueRef ownArray (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind);
	LLVMValueRef tryArrayAddress (const cloth::Expression &array, AddressUse use, ObjectAccess *owner = nullptr, ReloadPointer *reload = nullptr);
	LLVMValueRef tryIndexAddress (const cloth::IndexExpression &index, AddressUse use, ObjectAccess *owner = nullptr, ReloadPointer *reload = nullptr);
	LLVMValueRef lowerArrayOffset (const cloth::Expression &index, LLVMTypeRef arrayType);
	LLVMValueRef arrayElementAddress (LLVMTypeRef arrayType, LLVMValueRef slot, LLVMValueRef offset) const;
	LLVMValueRef         lowerStructLiteral (const cloth::StructLiteral &literal, const cloth::ExpressionInfo &info);
	LLVMValueRef         lowerAs (const cloth::Expression &expression, const cloth::ResolvedType &destination, LLVMValueRef evaluated = nullptr);
	LLVMValueRef convertValue (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination, const cloth::Expression &at,
	                           const cloth::ExpressionInfo *cast = nullptr);
	LLVMValueRef lowerBinary (const cloth::BinaryExpression &binary, LLVMValueRef left = nullptr);
	LLVMValueRef lowerBuiltinEquality (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);
	LLVMValueRef lowerSelectedBinary (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);
	LLVMValueRef compareValues (OperatorOperand left, OperatorOperand right, cloth::Operator op, const cloth::OperatorSelection *selection, bool negate,
	                            const cloth::Expression &at, bool directLeft = false, bool directRight = false, LLVMValueRef structReceiver = nullptr);
	LLVMValueRef lowerUnaryOperator (const cloth::Expression &operand, const cloth::ExpressionInfo &info);
	LLVMValueRef lowerUnaryOperator (const cloth::Expression &source, const cloth::OperatorSelection &selection, LLVMValueRef evaluated, bool check);
	LLVMValueRef callMember (const cloth::Symbol &symbol, const cloth::GenericInstance *instance, LLVMValueRef self, std::vector<LLVMValueRef> arguments);
	LLVMValueRef         rangeContains (const RangeValue &range, LLVMValueRef value, const cloth::ResolvedType &type) const;
	LLVMValueRef lowerRangeMembership (const cloth::BinaryExpression &binary);
	LLVMValueRef lowerGuardedAccess (const cloth::GuardedAccessExpression &access, const cloth::ResolvedType *result);
	LLVMValueRef lowerNullableFallback (const cloth::ElvisExpression &expression, const cloth::ResolvedType &result);
	LLVMValueRef         lowerLogical (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left);
	LLVMValueRef lowerContextOperand (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context, LLVMValueRef evaluated,
	                                  bool check);
	LLVMValueRef lowerCall (const cloth::CallExpression &call);
	LLVMValueRef         lowerArgument (const cloth::Expression &argument, const cloth::ResolvedType &type);
	std::vector<LLVMValueRef> lowerArguments (const std::vector<cloth::CallArgument> &supplied, const cloth::ExpressionInfo &info,
	                                          LLVMValueRef self = nullptr);
	LLVMValueRef              lowerObjectCall (const cloth::CallSite &call, const cloth::ExpressionInfo &info, const cloth::Expression *receiver);
	void                      initializeClass (const cloth::ClassDeclaration &decl);
	void                      invokeConstructor (const cloth::ExpressionInfo &info, std::vector<LLVMValueRef> arguments, LLVMValueRef self) const;
	LLVMValueRef              objectData (ObjectAccess access) const;
	LLVMValueRef              handleOrZero (LLVMValueRef value, const cloth::ResolvedType &type) const;
	LoweredValue              objectField (const cloth::Symbol &field, const ObjectAccess &access, const cloth::ResolvedType *receiver = nullptr) const;
	void                      validateReference (LLVMValueRef value, const cloth::ResolvedType &type, bool directSelf) const;
	LLVMValueRef              equalObjects (const ObjectAccess &left, const ObjectAccess &right, bool nullable, bool check) const;
	LLVMValueRef              equalNumbers (const ObjectAccess &left, const ObjectAccess &right) const;
	LLVMValueRef              numberIs (const ObjectAccess &value, const cloth::ResolvedType &target) const;
	void                      validateWrite (const ObjectAccess &owner) const;
	void                      lowerStatementBody (const cloth::Statement &statement);
	void                      lowerLibraryIntrinsic (cloth::LibraryIntrinsic intrinsic, LLVMValueRef function);

	bool         hasTerminatingDefault (const cloth::ExpressionInfo &info) const;
	LLVMValueRef afterTerminatingDefault (const cloth::ExpressionInfo &info) const;
	LLVMValueRef lowerConstruction (const cloth::ClassCreationExpression &creation, const cloth::ExpressionInfo &info);
	LLVMValueRef lowerExit (const cloth::CallExpression &call, const cloth::BuiltinCall &builtin);

	void         lowerBinding (const cloth::BindingDeclaration &binding);
	void                     guardBindingConstraint (const cloth::Token &write, LLVMValueRef value);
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
	void         storeExpression (const LoweredValue &target, const cloth::Expression &value, const cloth::Token *write = nullptr);
	void storeCompound (const LoweredValue &target, const cloth::BinaryExpression &compound);
	void         lowerUpdate (const LoweredValue &target, const cloth::Expression &read, cloth::Operator op, const cloth::Token *write = nullptr);
	LoweredValue mutableTarget (const cloth::Statement &write, const cloth::Token &name) const;

	ModuleFunctions                                                 &mf_functions;
	LLVMBuilderRef                                                   ir_builder;
	const cloth::DeclarationInfo                                    &di_function;
	cloth::ResolvedType                                              rt_self;
	const cloth::BodyFacts                                          &bf_body;
	ResultView                                                       rv_returns;
	ResultExit                                                      *re_deferred     = nullptr;
	LLVMValueRef                                                     ir_self         = nullptr;
	LLVMValueRef                                                     ir_statePayload = nullptr;
	cloth::ReceiverChecks                                            rc_write        = {};
	detail::ScalarLowering                                           sl_scalars;
	detail::BuiltinLowering                                          bl_builtins;
	ArrayLifetimes                                                   al_arrays;
	std::optional<LoweredValue>                                      lv_self;
	std::unordered_map<const cloth::GuardedReceiver *, LoweredValue> m_guardedPlaces;
	std::unordered_map<const cloth::Token *, LoweredValue>           m_locals;
	std::unordered_map<const cloth::GuardedReceiver *, LLVMValueRef> m_guardedPayloads;
	std::unordered_map<const cloth::LoopTarget *, LoopBlocks>        m_loopBlocks;
};

FunctionLowering::FunctionLowering (ModuleFunctions &functions, const LLVMBuilderRef builder, const detail::FunctionBodyToEmit &body) :
        mf_functions(functions),
        ir_builder(builder),
        di_function(functions.signature(*body.symbol, body.instance)),
        rt_self(body.host ? *body.host : functions.receiverType(*body.symbol, body.instance)),
        bf_body(functions.bodyFacts(body, rt_self)),
        rv_returns(di_function.returns),
        sl_scalars(functions.module, builder, functions.program.layout),
        bl_builtins(functions.module, builder, sl_scalars),
        al_arrays(functions.module, builder) {
}

const LoweredValue *FunctionLowering::findLocal (const cloth::Token *declaration) const {
	const auto it_local = m_locals.find(declaration);
	return it_local == m_locals.end() ? nullptr : &it_local->second;
}

const LoweredValue *FunctionLowering::namedLocal (const cloth::Expression &expression) const {
	if (const auto *guard = dynamic_cast<const cloth::GuardedReceiver *>(&expression)) {
		const auto it = m_guardedPlaces.find(guard);
		return it == m_guardedPlaces.end() ? nullptr : &it->second;
	}
	if (!dynamic_cast<const cloth::NameExpression *>(&expression)) return nullptr;
	if (lv_self && bf_body.isDirectReceiver(expression)) return &*lv_self;
	return findLocal(bf_body.expressions.at(&expression).binding);
}

LLVMValueRef FunctionLowering::readValue (const LoweredValue &value, const cloth::ResolvedType &view) const {
	if (value.owner.permission) checkOwner(value.owner);
	const LLVMValueRef operand = value.address().operand;
	const LLVMValueRef ir_value =
	        value.storage == ValueStorage::Direct ? operand :
	        growable::ownsBuffer(value.type)      ? LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(value.type), operand, "") :
	                                                mf_functions.valueTypes.loadLocal(ir_builder, value.type, operand, value.place);
	// The checked read can see the payload while the local or field still stores the whole nullable.
	return value.type.nullable() && !view.nullable() ? detail::nullable::payload(ir_builder, ir_value) : ir_value;
}

bool isBuiltinOperation (const cloth::ExpressionInfo &info) {
	return !info.symbol && !info.leftContext && !info.rightContext && !info.argumentContract && !info.dispatch;
}

const cloth::Expression &resultSource (const cloth::Expression &producer, std::size_t slot) {
	const auto *list = dynamic_cast<const cloth::ResultListExpression *>(&producer);
	return list ? *list->values.at(slot) : producer;
}

LLVMValueRef FunctionLowering::lowerAs (const cloth::Expression &expression, const cloth::ResolvedType &destination, LLVMValueRef evaluated) {
	const cloth::ExpressionInfo &ei_source = bf_body.expressions.at(&expression);
	if (const auto *conditional = dynamic_cast<const cloth::IfExpression *>(&expression);
	    !evaluated && conditional && ei_source.resultKind() == cloth::ResultKind::Single &&
	    mf_functions.program.isNumber(destination.nullable() ? destination.element() : destination))
		return lowerIf(*conditional, ei_source.fallsThrough, ResultView(&destination, 1));
	const LLVMValueRef ir_value = evaluated ? evaluated : lowerExpression(expression);
	if (!ei_source.fallsThrough) return nullptr;
	return convertValue(ir_value, ei_source.types.front(), destination, expression);
}

LLVMValueRef FunctionLowering::convertValue (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination,
                                             const cloth::Expression &at, const cloth::ExpressionInfo *cast) {
	if (source == destination) return value;
	if (source.objectReference() && destination.objectReference()) return value;
	const auto destinationPayload = destination.nullable() ? destination.element() : destination;
	if (mf_functions.program.isNumber(destinationPayload)) {
		const auto primitive = source.nullable() ? source.element() : source;
		if (primitive.integer() || primitive.floating()) {
			const LLVMValueRef present = source.nullable() ? detail::nullable::presence(ir_builder, value) : nullptr;
			const LLVMValueRef payload = present ? detail::nullable::payload(ir_builder, value) : value;
			LLVMValueRef       boxed      = mf_functions.objects.boxNumber(ir_builder, primitive, destinationPayload, payload, present);
			const auto         sourceInfo = bf_body.expressions.find(&at);
			if (mf_functions.program.numberConstraintState && sourceInfo != bf_body.expressions.end()) {
				const auto bounds = bf_body.bindingConstraints.find(sourceInfo->second.binding);
				if (bounds != bf_body.bindingConstraints.end()) {
					const auto boxBound = [&] (const cloth::NumericConstant &bound) {
						return mf_functions.objects.boxNumber(ir_builder, primitive, destinationPayload,
						                                      detail::scalarConstant(LLVMTypeOf(payload), bound), nullptr);
					};
					const auto &range = bounds->second;
					boxed = detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::NumberConstrain,
					                           { boxed, mf_functions.dispatch.stateTag(*mf_functions.program.numberConstraintState),
					                             boxBound(range.lower), boxBound(range.upper),
					                             bl_builtins.number(8, range.upperInclusive) });
				}
			}
			return destination.nullable() ? detail::nullable::pack(ir_builder, boxed, present) : boxed;
		}
	}
	if (destination.nullable() && destination.element().objectReference()) {
		if (source.objectReference()) return detail::nullable::pack(ir_builder, value);
		if (source.nullable() && source.element().objectReference()) return value;
	}
	if (source.array() && destination.array() && (rows::supported(source) || rows::supported(destination)))
		return convertRectangular(value, source, destination);
	if (growable::supported(destination) && source.array() && source.element() == destination.element()) {
		const LLVMValueRef ir_count = LLVMConstInt(sl_scalars.type(cloth::ResolvedType(cloth::KUsize)), LLVMGetArrayLength2(LLVMTypeOf(value)), false);
		const LLVMValueRef cells = mf_functions.valueTypes.slotType(source) == LLVMTypeOf(value) ? storeInEntrySlot(value) : localSlot(source, value);
		return growable::borrow(ir_builder, mf_functions.valueTypes.localType(destination), cells, ir_count);
	}
	if (growable::supported(source) && destination.array() && source.element() == destination.element()) {
		const LLVMTypeRef ty_fixed = mf_functions.valueTypes.localType(destination);
		if (!ty_fixed) throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a representable fixed-size array");
		const growable::Elements elements  = growable::elements(ir_builder, value);
		const std::uint64_t      u64_count = LLVMGetArrayLength2(ty_fixed);
		sl_scalars.checkArrayLength(elements.length, u64_count);
		return u64_count ? mf_functions.valueTypes.loadLocal(ir_builder, destination, elements.data) : LLVMConstNull(ty_fixed);
	}
	if (!destination.nullable()) return cast ? sl_scalars.checkedCast(value, source, destination, *cast) : sl_scalars.convert(value, source, destination);
	const cloth::ResolvedType rt_payload = destination.element();
	if (source == cloth::ResolvedType(cloth::KNull)) return LLVMConstNull(mf_functions.valueTypes.localType(destination));
	if (source == rt_payload) return detail::nullable::pack(ir_builder, value);
	if (source.array() && rt_payload.array()) return detail::nullable::pack(ir_builder, convertValue(value, source, rt_payload, at, cast));
	const LLVMValueRef        ir_presence = source.nullable() ? detail::nullable::presence(ir_builder, value) : nullptr;
	const cloth::ResolvedType rt_from     = source.nullable() ? source.element() : source;
	if (ir_presence && rt_from.array() && rt_payload.array()) {
		// Only a present buffer has an extent to check or cells to capture.
		const LLVMBasicBlockRef bb_absent  = LLVMGetInsertBlock(ir_builder);
		const LLVMBasicBlockRef bb_present = appendBlock("array.present");
		const LLVMBasicBlockRef bb_end     = appendBlock("array.converted");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(ir_presence), bb_present, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_present);
		const LLVMValueRef ir_array   = convertValue(detail::nullable::payload(ir_builder, value), rt_from, rt_payload, at, cast);
		LLVMValueRef       v_values[] = { LLVMConstNull(mf_functions.valueTypes.localType(destination)), detail::nullable::pack(ir_builder, ir_array) };
		LLVMBasicBlockRef  v_blocks[] = { bb_absent, LLVMGetInsertBlock(ir_builder) };
		LLVMBuildBr(ir_builder, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		const LLVMValueRef ir_result = LLVMBuildPhi(ir_builder, LLVMTypeOf(v_values[0]), "");
		LLVMAddIncoming(ir_result, v_values, v_blocks, 2);
		return ir_result;
	}
	if (ir_presence) {
		value = detail::nullable::payload(ir_builder, value);
		// An absent payload must pass through a checked float-to-integer cast without raising a runtime error.
		if (rt_from.floating() && rt_payload.integer())
			value = LLVMBuildSelect(ir_builder, sl_scalars.predicate(ir_presence), value, LLVMConstNull(LLVMTypeOf(value)), "");
	}
	const LLVMValueRef ir_payload = cast ? sl_scalars.checkedCast(value, rt_from, rt_payload, *cast) : sl_scalars.convert(value, rt_from, rt_payload);
	return detail::nullable::pack(ir_builder, ir_payload, ir_presence);
}

LLVMValueRef FunctionLowering::lowerExpression (const cloth::Expression &expression) {
	const cloth::ExpressionFacts &ef_expressions = bf_body.expressions;
	const cloth::ExpressionInfo  &ei_value       = ef_expressions.at(&expression);
	const cloth::ResolvedType    *rt_result      = ei_value.resultKind() == cloth::ResultKind::Single ? &ei_value.types.front() : nullptr;
	if (const auto *ie_conditional = dynamic_cast<const cloth::IfExpression *>(&expression)) {
		return lowerIf(*ie_conditional, ei_value.fallsThrough, ei_value.types);
	}
	if (const auto *ga_access = dynamic_cast<const cloth::GuardedAccessExpression *>(&expression)) return lowerGuardedAccess(*ga_access, rt_result);
	if (const auto *gr_payload = dynamic_cast<const cloth::GuardedReceiver *>(&expression)) return m_guardedPayloads.at(gr_payload);
	if (const auto *ee_fallback = dynamic_cast<const cloth::ElvisExpression *>(&expression)) {
		if (!isBuiltinOperation(ei_value)) return lowerSelectedBinary({ ee_fallback->left, ee_fallback->op, ee_fallback->fallback }, ei_value, nullptr);
		if (!ef_expressions.at(ee_fallback->left.get()).fallsThrough) return lowerExpression(*ee_fallback->left);
		if (rt_result && mf_functions.valueTypes.localType(*rt_result)) return lowerNullableFallback(*ee_fallback, *rt_result);
		if (!ei_value.fallsThrough && dynamic_cast<const cloth::NullLiteral *>(ee_fallback->left.get())) return lowerExpression(*ee_fallback->fallback);
	}
	if (const auto *rl_list = dynamic_cast<const cloth::ResultListExpression *>(&expression)) {
		std::vector<LLVMValueRef> v_values;
		v_values.reserve(rl_list->values.size());
		for (const cloth::ExpressionPtr &ep_value : rl_list->values) {
			const LLVMValueRef           ir_value = lowerExpression(*ep_value);
			const cloth::ExpressionInfo &ei_item  = ef_expressions.at(ep_value.get());
			if (!ei_item.fallsThrough) return nullptr;
			v_values.push_back(snapshot(ei_item.types.front(), ir_value));
		}
		return detail::packResults(ir_builder, v_values);
	}
	if (const auto *sl_literal = dynamic_cast<const cloth::StructLiteral *>(&expression)) return lowerStructLiteral(*sl_literal, ei_value);
	if (const auto *al_literal = dynamic_cast<const cloth::ArrayLiteral *>(&expression)) return lowerArrayLiteral(*al_literal, ei_value);
	if (const auto *index = dynamic_cast<const cloth::IndexExpression *>(&expression)) {
		if (ei_value.indexed) return lowerIndexed(*index, *ei_value.indexed, ei_value);
		if (isBuiltinOperation(ei_value)) return lowerIndex(*index, ei_value);
	}
	if (const auto *fa_read = dynamic_cast<const cloth::FieldAccessExpression *>(&expression)) {
		if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::EnumCase)
			return LLVMConstInt(sl_scalars.type(*rt_result), ei_value.symbol->enumCaseOrdinal, false);
		if (ei_value.symbol && std::holds_alternative<const cloth::EnumFieldDeclaration *>(ei_value.symbol->declaration)) {
			const LLVMValueRef ir_tag = lowerExpression(*fa_read->receiver);
			if (!ir_tag) return nullptr;
			const LLVMValueRef ir_field = mf_functions.enumPayloads.read(ir_builder, *ei_value.symbol, ir_tag, fa_read->getSpan());
			return readValue(
			        { .operand = ir_field, .type = *mf_functions.program.declarations.at(ei_value.symbol).value, .storage = ValueStorage::Direct },
			        *rt_result);
		}
		const std::optional<LoweredValue> opt_field = lowerField(*fa_read);
		return opt_field ? readValue(*opt_field, *rt_result) : nullptr;
	}
	if (dynamic_cast<const cloth::NullLiteral *>(&expression) && rt_result) {
		if (const LLVMTypeRef ty_null = mf_functions.valueTypes.localType(*rt_result)) return LLVMConstNull(ty_null);
	}
	if (dynamic_cast<const cloth::NumberLiteral *>(&expression) || dynamic_cast<const cloth::BooleanLiteral *>(&expression)) {
		return detail::scalarConstant(sl_scalars.type(*rt_result), ei_value.numericConstant);
	}
	if (const auto *text = dynamic_cast<const cloth::InterpolatedString *>(&expression)) {
		std::vector<LLVMValueRef> parts;
		for (const auto &part : text->parts) {
			const auto         format = bf_body.textConversions.find(part.get());
			const LLVMValueRef value  = format != bf_body.textConversions.end() ? formatExpression(*part, format->second) : lowerExpression(*part);
			if (!value) return nullptr;
			parts.push_back(value);
		}
		return bl_builtins.join(parts);
	}
	if (const auto *cl_literal = dynamic_cast<const cloth::CharacterLiteral *>(&expression)) {
		return LLVMConstInt(sl_scalars.type(*rt_result), cl_literal->value, false);
	}
	if (const auto *sl_literal = dynamic_cast<const cloth::StringLiteral *>(&expression))
		return detail::string_value::literal(mf_functions.module, *sl_literal);
	if (dynamic_cast<const cloth::NameExpression *>(&expression)) {
		if (const auto it_deferred = bf_body.deferredBindings.find(ei_value.binding); it_deferred != bf_body.deferredBindings.end())
			return lowerDeferred(it_deferred->second, *rt_result);
		if (const LoweredValue *lv_local = namedLocal(expression)) return readValue(*lv_local, *rt_result);
		if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Function) return mf_functions.declareFunction(*ei_value.symbol);
		if (ir_self && bf_body.isDirectReceiver(expression)) return ir_self;
		if (ir_self && ei_value.symbol && std::holds_alternative<const cloth::EnumFieldDeclaration *>(ei_value.symbol->declaration))
			return mf_functions.enumPayloads.read(ir_builder, *ei_value.symbol, ir_self, expression.getSpan());
		if (ir_self && detail::isStoredField(ei_value.symbol)) return readValue(selfField(*ei_value.symbol), *rt_result);
	}
	const bool stateSymbol = ei_value.symbol &&
	                         (ei_value.symbol->kind == cloth::SymbolKind::State || ei_value.symbol->kind == cloth::SymbolKind::StateAttachment);
	if (!stateSymbol && !ei_value.fallsThrough) {
		if (const auto *transition = dynamic_cast<const cloth::StateTransitionExpression *>(&expression)) return lowerExpression(*transition->receiver);
	}
	if (stateSymbol) {
		if (dynamic_cast<const cloth::NameExpression *>(&expression)) {
			const auto &selection = stateSelection(*ei_value.symbol, rt_self);
			return readValue({ .operand = ir_statePayload, .type = selection.payload, .storage = ValueStorage::Direct }, *rt_result);
		}
		if (const auto *test = dynamic_cast<const cloth::TypeCheckExpression *>(&expression)) {
			const LLVMValueRef self = lowerExpression(*test->operand);
			if (!self) return nullptr;
			const auto        &source = ef_expressions.at(test->operand.get()).types.front();
			if (ei_value.symbol == mf_functions.program.numberConstraintState && (source.integer() || source.floating()))
				return bl_builtins.number(8, bf_body.bindingConstraints.contains(ef_expressions.at(test->operand.get()).binding));
			return detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::HasState,
			                          { handleOrZero(self, source), mf_functions.dispatch.stateTag(*ei_value.symbol),
			                            bl_builtins.number(8, bf_body.isDirectReceiver(*test->operand)) });
		}
		const auto *transition = dynamic_cast<const cloth::StateTransitionExpression *>(&expression);
		if (const auto *cast = dynamic_cast<const cloth::CastExpression *>(&expression); transition || cast) {
			const auto &source = transition ? *transition->receiver : *cast->operand;
			if (const LLVMValueRef self = lowerExpression(source)) {
				if (transition && transition->leavesState())
					return detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::Leave,
					                          { self, mf_functions.dispatch.stateTag(*ei_value.symbol) });
				enterState(self,
				           stateSelection(*ei_value.symbol,
				                          bf_body.isDirectReceiver(source) ? rt_self : ef_expressions.at(&source).types.front()),
				           transition ? transition->payload.get() : nullptr);
			}
			return nullptr;
		}
	}
	if (const auto *deletion = dynamic_cast<const cloth::ClassDeletionExpression *>(&expression)) {
		const LLVMValueRef receiver = lowerExpression(*deletion->receiver);
		if (!receiver) return nullptr;
		const LLVMValueRef handle = handleOrZero(receiver, ef_expressions.at(deletion->receiver.get()).types.front());
		return detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::Delete, { handle, LLVMConstNull(LLVMTypeOf(handle)) });
	}
	if (const auto *creation = dynamic_cast<const cloth::ClassCreationExpression *>(&expression)) return lowerConstruction(*creation, ei_value);
	if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Operator) {
		if (const auto *unary = dynamic_cast<const cloth::UnaryExpression *>(&expression)) return lowerUnaryOperator(*unary->operand, ei_value);
		if (const auto *cast = dynamic_cast<const cloth::CastExpression *>(&expression)) return lowerUnaryOperator(*cast->operand, ei_value);
		if (const auto *test = dynamic_cast<const cloth::TypeCheckExpression *>(&expression)) return lowerUnaryOperator(*test->operand, ei_value);
	}
	if (const auto *ce_call = dynamic_cast<const cloth::CallExpression *>(&expression)) {
		return lowerCall(*ce_call);
	}
	if (const auto *ce_cast = dynamic_cast<const cloth::CastExpression *>(&expression); ce_cast && isBuiltinOperation(ei_value)) {
		if (!ei_value.fallsThrough || ei_value.resultKind() == cloth::ResultKind::Empty) {
			lowerExpression(*ce_cast->operand);
			return nullptr;
		}
		const cloth::ResultTypes &v_source = ef_expressions.at(ce_cast->operand.get()).types;
		if (rt_result && mf_functions.valueTypes.localType(*rt_result) && v_source.size() == 1 && mf_functions.valueTypes.localType(v_source.front())) {
			if (mf_functions.program.isNumber(rt_result->nullable() ? rt_result->element() : *rt_result) &&
			    (v_source.front().integer() || v_source.front().floating()))
				return lowerAs(*ce_cast->operand, *rt_result);
			const LLVMValueRef value = lowerExpression(*ce_cast->operand);
			if (ei_value.receiverChecks.atAccess) validateReference(value, v_source.front(), bf_body.isDirectReceiver(*ce_cast->operand));
			return convertValue(value, v_source.front(), *rt_result, *ce_cast->operand, &ei_value);
		}
	}
	if (const auto *call = dynamic_cast<const cloth::StateCallExpression *>(&expression))
		return lowerObjectCall(*call, ei_value, &call->objectReceiver(ei_value.dispatch && ei_value.dispatch->qualifier));
	if (const auto *mc_call = dynamic_cast<const cloth::MemberCallExpression *>(&expression)) {
		if (!ef_expressions.at(mc_call->receiver.get()).fallsThrough) return lowerExpression(*mc_call->receiver);
		if (ei_value.arrayMutation) return lowerArrayMutation(*mc_call, *ei_value.arrayMutation);
		if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Method) return lowerObjectCall(*mc_call, ei_value, mc_call->receiver.get());
	}
	if (const auto *pa_provider = dynamic_cast<const cloth::ProviderAccessExpression *>(&expression)) {
		if (!ei_value.fallsThrough && isBuiltinOperation(ei_value)) return lowerExpression(*pa_provider->receiver);
		if (ei_value.symbol && ei_value.symbol->kind == cloth::SymbolKind::Operator) return lowerUnaryOperator(*pa_provider->receiver, ei_value);
		if (ei_value.provider) return lowerProvider(*pa_provider, ei_value, *ei_value.provider);
	}
	if (const auto *tc_test = dynamic_cast<const cloth::TypeCheckExpression *>(&expression)) {
		if (const auto it_test = bf_body.valueTests.find(tc_test); it_test != bf_body.valueTests.end()) return lowerBinary(*it_test->second);
		if (!ei_value.fallsThrough) return lowerExpression(*tc_test->operand);
		if (ei_value.testedType && !ei_value.argumentContract) {
			const auto &target        = *ei_value.testedType;
			const auto  targetPayload = target.nullable() ? target.element() : target;
			const auto &source        = ef_expressions.at(tc_test->operand.get()).types.front();
			const auto  sourcePayload = source.nullable() ? source.element() : source;
			const bool  boxed         = mf_functions.program.isNumber(sourcePayload);
			if (target.objectReference() || valueReceiver(targetPayload) || (boxed && targetPayload.objectReference())) {
				const LLVMValueRef operand = lowerExpression(*tc_test->operand);
				if (!operand) return nullptr;
				const LLVMTypeRef boolean       = sl_scalars.type(*rt_result);
				if (boxed) {
					const LLVMValueRef match =
					        numberIs({ .handle = handleOrZero(operand, source), .directSelf = bf_body.isDirectReceiver(*tc_test->operand) },
					                 targetPayload);
					if (source.nullable() && target.nullable())
						return LLVMBuildSelect(ir_builder, sl_scalars.predicate(detail::nullable::presence(ir_builder, operand)), match,
						                       LLVMConstInt(boolean, 1, false), "");
					return match;
				}
				if (target.objectReference() && sourcePayload.objectReference())
					return detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::Is,
					                          { handleOrZero(operand, source), mf_functions.objects.typeTag(target),
					                            LLVMConstInt(boolean, bf_body.isDirectReceiver(*tc_test->operand), false) });
				const bool matchesPresent = target.objectReference() ? ei_value.primitiveMatchesTest : sourcePayload == targetPayload;
				const bool matchesAbsent  = target.nullable();
				if (!source.nullable() || matchesPresent == matchesAbsent) return LLVMConstInt(boolean, matchesPresent, false);
				const LLVMValueRef present = detail::nullable::presence(ir_builder, operand);
				return matchesPresent ? present : sl_scalars.boolean(LLVMBuildIsNull(ir_builder, present, ""));
			}
		}
	}
	if (const auto *ue_unary = dynamic_cast<const cloth::UnaryExpression *>(&expression); ue_unary && isBuiltinOperation(ei_value)) {
		if (!ei_value.fallsThrough) return lowerExpression(*ue_unary->operand);
		if (rt_result && sl_scalars.type(*rt_result)) {
			const LLVMValueRef ir_operand = lowerExpression(*ue_unary->operand);
			switch (ue_unary->op.getOperator()) {
			case cloth::OPlus:
				return ir_operand;
			case cloth::OMinus:
				return rt_result->floating() ? LLVMBuildFNeg(ir_builder, ir_operand, "") : LLVMBuildNeg(ir_builder, ir_operand, "");
			case cloth::OTilde:
				return LLVMBuildNot(ir_builder, ir_operand, "");
			case cloth::ONot:
				return sl_scalars.boolean(LLVMBuildNot(ir_builder, sl_scalars.predicate(ir_operand), ""));
			default:
				break;
			}
		}
	}
	if (const auto *be_binary = dynamic_cast<const cloth::BinaryExpression *>(&expression)) {
		return lowerBinary(*be_binary);
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering does not support this expression",
	                           { { .span = expression.getSpan(), .text = "unsupported expression" } });
}

LLVMValueRef FunctionLowering::lowerUntilExit (const std::vector<cloth::ExpressionPtr> &elements) {
	for (const cloth::ExpressionPtr &ep_element : elements) {
		lowerExpression(*ep_element);
		if (!bf_body.expressions.at(ep_element.get()).fallsThrough) break;
	}
	return nullptr;
}

LLVMValueRef FunctionLowering::convertRectangular (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::ResolvedType &destination) {
	auto               &types      = mf_functions.valueTypes;
	const LLVMModuleRef module     = mf_functions.module;
	const auto          layout     = rows::layout(module, mf_functions.program, source);
	const LLVMTypeRef   resultType = types.localType(destination);
	if (!resultType || rows::openType(source) != rows::openType(destination))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM rectangular array conversion requires matching row and leaf types");
	if (!rows::supported(source)) {
		const auto         open       = rows::openType(source);
		const LLVMTypeRef  descriptor = types.localType(open);
		const LLVMValueRef owner      = allocateArrayOwner(open, ArrayLifetimes::Kind::Temporary);
		rows::call(ir_builder, module, "cloth_rt_rows_from_flat",
		           { owner, storeInEntrySlot(value), storeInEntrySlot(rows::shape(descriptor, source)), layout.rank, layout.stride, layout.alignment });
		value = LLVMBuildLoad2(ir_builder, descriptor, owner, "");
	}
	if (!rows::supported(destination)) {
		const LLVMValueRef slot     = detail::allocateEntrySlot(ir_builder, resultType);
		const LLVMValueRef expected = rows::shape(LLVMTypeOf(value), destination);
		rows::call(ir_builder, module, "cloth_rt_rows_to_flat",
		           { slot, storeInEntrySlot(value), storeInEntrySlot(expected), layout.rank, layout.stride });
		return LLVMBuildLoad2(ir_builder, resultType, slot, "");
	}
	if (const auto count = destination.arrayExtent()) sl_scalars.checkArrayLength(LLVMBuildExtractValue(ir_builder, value, 1, ""), *count);
	auto dimension = destination.element();
	for (unsigned i = 2; dimension.array(); ++i, dimension = dimension.element()) {
		if (const auto count = dimension.arrayExtent()) {
			LLVMValueRef       extent   = LLVMBuildExtractValue(ir_builder, value, i, "");
			const LLVMValueRef length   = LLVMBuildExtractValue(ir_builder, extent, 0, "");
			const LLVMValueRef known    = LLVMBuildExtractValue(ir_builder, extent, 1, "");
			const LLVMValueRef expected = LLVMConstInt(LLVMTypeOf(length), *count, false);
			sl_scalars.checkArrayLength(LLVMBuildSelect(ir_builder, known, length, expected, ""), *count);
			extent = LLVMBuildInsertValue(ir_builder, extent, expected, 0, "");
			extent = LLVMBuildInsertValue(ir_builder, extent, LLVMConstAllOnes(LLVMTypeOf(known)), 1, "");
			value  = LLVMBuildInsertValue(ir_builder, value, extent, i, "");
		}
	}
	return value;
}

LLVMValueRef FunctionLowering::lowerArrayLiteral (const cloth::ArrayLiteral &literal, const cloth::ExpressionInfo &info) {
	struct DynamicElement {
		unsigned     index;
		LLVMValueRef value;
	};

	if (!info.fallsThrough) return lowerUntilExit(literal.elements);
	const cloth::ResolvedType &rt_array = info.types.front();
	const LLVMTypeRef          ty_array = mf_functions.valueTypes.localType(rt_array);
	if (!ty_array)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a fixed array with supported element storage",
		                           { { .span = literal.getSpan(), .text = "unsupported array literal" } });
	if (rows::supported(rt_array)) {
		const LLVMModuleRef module = mf_functions.module;
		const auto          layout = rows::layout(module, mf_functions.program, rt_array);
		const LLVMValueRef  slot   = allocateArrayOwner(rt_array, ArrayLifetimes::Kind::Temporary);
		const LLVMTypeRef   word   = LLVMTypeOf(layout.rank);
		const LLVMValueRef  empty  = LLVMBuildInsertValue(ir_builder, rows::shape(ty_array, rt_array), LLVMConstNull(word), 1, "");
		LLVMBuildStore(ir_builder, empty, slot);
		const auto rowType = rows::openType(rt_array.element());
		if (!literal.elements.empty())
			rows::call(ir_builder, module, "cloth_rt_rows_reserve", { slot, LLVMConstInt(word, literal.elements.size(), false), layout.rank });
		for (size_t i = 0; i < literal.elements.size(); ++i) {
			const LLVMValueRef row = lowerAs(*literal.elements[i], rowType);
			rows::call(ir_builder, module, "cloth_rt_rows_insert",
			           { slot, LLVMConstInt(word, i, false), storeInEntrySlot(row), layout.rank, layout.stride, layout.alignment });
		}
		return LLVMBuildLoad2(ir_builder, ty_array, slot, "");
	}
	const cloth::ResolvedType   rt_element = rt_array.element();
	const LLVMTypeRef           ty_element = LLVMGetElementType(ty_array);
	std::vector<LLVMValueRef>   v_constants;
	std::vector<DynamicElement> v_dynamic;
	v_constants.reserve(literal.elements.size());
	for (const cloth::ExpressionPtr &ep_element : literal.elements) {
		LLVMValueRef ir_element = snapshot(rt_element, lowerAs(*ep_element, rt_element));
		if (!LLVMIsConstant(ir_element)) {
			v_dynamic.push_back({ .index = static_cast<unsigned>(v_constants.size()), .value = ir_element });
			ir_element = LLVMConstNull(ty_element);
		}
		v_constants.push_back(ir_element);
	}
	// Building one constant avoids retaining a full intermediate array for every literal element.
	LLVMValueRef ir_array = LLVMConstArray2(ty_element, v_constants.data(), v_constants.size());
	for (const DynamicElement &de_element : v_dynamic) ir_array = LLVMBuildInsertValue(ir_builder, ir_array, de_element.value, de_element.index, "");
	return ir_array;
}

LLVMValueRef FunctionLowering::lowerArrayOffset (const cloth::Expression &index, LLVMTypeRef arrayType) {
	const LLVMValueRef ir_index = lowerExpression(index);
	if (!ir_index) return nullptr;
	const cloth::ResolvedType &rt_index = bf_body.expressions.at(&index).types.front();
	return sl_scalars.checkedArrayIndex(ir_index, rt_index.unsignedInteger(), LLVMGetArrayLength2(arrayType));
}

LLVMValueRef FunctionLowering::arrayElementAddress (LLVMTypeRef arrayType, LLVMValueRef slot, LLVMValueRef offset) const {
	LLVMValueRef v_indices[] = { LLVMConstNull(LLVMTypeOf(offset)), offset };
	return LLVMBuildGEP2(ir_builder, arrayType, slot, v_indices, 2, "");
}

ArrayBuffer FunctionLowering::lowerArrayBuffer (const cloth::Expression &operand, AddressUse use, bool needCells, const OperatorOperand *captured) {
	const cloth::ResolvedType &rt_operand = captured ? captured->type : bf_body.expressions.at(&operand).types.front();
	LLVMValueRef               evaluated  = captured ? captured->value : nullptr;
	const LLVMValueRef         ir_true    = LLVMConstAllOnes(LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module)));
	if (growable::ownsBuffer(rt_operand)) {
		if (!evaluated) evaluated = lowerExpression(operand);
		const LoweredValue *lv_local = captured ? nullptr : namedLocal(operand);
		// A mutable receiver can be resized or replaced while its captured elements are still in use.
		if (needCells && use == AddressUse::ReadOnly && (!lv_local || lv_local->storage == ValueStorage::MutableSlot)) {
			const LLVMValueRef ir_copy = ownArray(rt_operand, evaluated, ArrayLifetimes::Kind::Temporary);
			evaluated                  = LLVMBuildLoad2(ir_builder, LLVMTypeOf(evaluated), ir_copy, "");
		}
		LLVMValueRef ir_present = ir_true;
		if (rt_operand.nullable()) {
			ir_present = sl_scalars.predicate(detail::nullable::presence(ir_builder, evaluated));
			evaluated  = detail::nullable::payload(ir_builder, evaluated);
		}
		const growable::Elements elements = growable::elements(ir_builder, evaluated);
		return { .address = needCells ? elements.data : nullptr, .present = ir_present, .length = elements.length, .descriptor = evaluated };
	}
	const bool                b_nullable = rt_operand.nullable();
	const cloth::ResolvedType rt_payload = b_nullable ? rt_operand.element() : rt_operand;
	const LLVMTypeRef         ty_buffer  = mf_functions.valueTypes.localType(rt_payload);
	const LLVMValueRef        ir_length  = LLVMConstInt(sl_scalars.type(cloth::ResolvedType(cloth::KUsize)), LLVMGetArrayLength2(ty_buffer), false);
	// A shape-only comparison needs effects, presence and length. A mutable slot's tag can be read immediately.
	// A snapshot of descriptor-bearing cells has a different stride from the physical buffer.
	if (!evaluated && (!needCells || mf_functions.valueTypes.slotType(rt_payload) == ty_buffer)) {
		if (const LLVMValueRef ir_slot = tryArrayAddress(operand, needCells ? use : AddressUse::Read)) {
			if (!b_nullable) return { .address = needCells ? ir_slot : nullptr, .present = ir_true, .length = ir_length };
			return { .address = needCells ? detail::nullable::payloadAddress(ir_builder, ty_buffer, ir_slot) : nullptr,
				 .present = sl_scalars.predicate(detail::nullable::loadPresence(ir_builder, ir_slot)),
				 .length  = ir_length };
		}
	}
	if (!evaluated) evaluated = lowerExpression(operand);
	if (needCells && use == AddressUse::ReadOnly) evaluated = snapshot(rt_operand, evaluated);
	const LLVMValueRef ir_present = b_nullable ? sl_scalars.predicate(detail::nullable::presence(ir_builder, evaluated)) : ir_true;
	const LLVMValueRef ir_slot    = needCells ? storeInEntrySlot(b_nullable ? detail::nullable::payload(ir_builder, evaluated) : evaluated) : nullptr;
	return { .address = ir_slot, .present = ir_present, .length = ir_length };
}

LLVMValueRef FunctionLowering::tryLowerArrayEquality (const cloth::BinaryExpression &binary, LLVMValueRef left, const cloth::ResolvedType &leftType,
                                                      const cloth::ResolvedType &rightType) {
	if (!cloth::semantic::hasArrayShape(leftType) || !cloth::semantic::hasArrayShape(rightType)) return nullptr;
	const cloth::ResolvedType          rt_left  = leftType.nullable() ? leftType.element() : leftType;
	const cloth::ResolvedType          rt_right = rightType.nullable() ? rightType.element() : rightType;
	const std::optional<std::uint64_t> opt_left = rt_left.arrayExtent(), opt_right = rt_right.arrayExtent();
	if ((!opt_left && !growable::ownsBuffer(rt_left)) || (!opt_right && !growable::ownsBuffer(rt_right))) return nullptr;
	const bool rectangular = rows::supported(rt_left) || rows::supported(rt_right);
	if (rectangular && rows::openType(rt_left) != rows::openType(rt_right)) return nullptr;
	cloth::ResolvedType rt_leaf = rt_left;
	rt_leaf.suffixes.clear();
	const cloth::ResolvedType *rt_endpoint = cloth::semantic::rangeEndpoint(rt_leaf);
	const auto                &info        = bf_body.expressions.at(&binary);
	if (!info.elementEquality && !info.nestedEqualityMayCall && !(rt_endpoint && rt_endpoint->integer()) && !sl_scalars.type(rt_leaf) &&
	    !rt_leaf.objectReference() && rt_leaf != cloth::ResolvedType(cloth::KString))
		return nullptr;

	const LLVMTypeRef ty_left = mf_functions.valueTypes.localType(rt_left), ty_right = mf_functions.valueTypes.localType(rt_right);
	if (!ty_left || !ty_right) return nullptr;
	const bool b_growable = rectangular || !opt_left || !opt_right;
	// A fixed shape mismatch or a known empty operand needs no cells, even if the other operand has effects.
	const bool       b_differentShapes = !b_growable && ty_left != ty_right;
	const bool       b_needCells       = !b_differentShapes && opt_left != 0 && opt_right != 0;
	const AddressUse au_left = !info.nestedEqualityMayCall && !info.rightContext && namedLocal(*binary.right) ? AddressUse::Read : AddressUse::ReadOnly;
	const auto       buffer = [&] (const cloth::Expression &source, const cloth::ResolvedType &type, const std::optional<cloth::OperatorSelection> &context,
                                 LLVMValueRef value, bool check, AddressUse use) {
                if (context) value = lowerUnaryOperator(source, *context, value, check);
		if (rectangular) {
			auto open = rows::openType(type.nullable() ? type.element() : type);
			if (type.nullable()) open.suffixes.emplace_back(cloth::toString(cloth::OQuestion));
			if (open != type) {
				if (!value) value = lowerExpression(source);
				const OperatorOperand captured{ .value = convertValue(value, type, open, source), .type = open };
				return lowerArrayBuffer(source, use, b_needCells, &captured);
			}
		}
		if (!value) return lowerArrayBuffer(source, use, b_needCells);
                const OperatorOperand captured{ .value = value, .type = type };
                return lowerArrayBuffer(source, use, b_needCells, &captured);
	};
	const ArrayBuffer ab_left  = buffer(*binary.left, leftType, info.leftContext, left, info.receiverChecks.beforeArguments, au_left);
	const ArrayBuffer ab_right = buffer(*binary.right, rightType, info.rightContext, nullptr, info.receiverChecks.atAccess,
	                                    info.nestedEqualityMayCall ? AddressUse::ReadOnly : AddressUse::Read);
	if (b_differentShapes) return LLVMBuildNot(ir_builder, LLVMBuildOr(ir_builder, ab_left.present, ab_right.present, ""), "");
	return equalArrayBuffers(rectangular ? rows::openType(rt_left) :
	                         !opt_right  ? rt_right :
	                                       rt_left,
	                         ab_left, ab_right, leftType.nullable() || rightType.nullable(), info, binary);
}

LLVMValueRef FunctionLowering::equalArrayBuffers (const cloth::ResolvedType &type, const ArrayBuffer &left, const ArrayBuffer &right, const bool checkPresence,
                                                  const cloth::ExpressionInfo &info, const cloth::Expression &at) {
	const LLVMValueRef ir_samePresence = LLVMBuildICmp(ir_builder, LLVMIntEQ, left.present, right.present, "");
	LLVMValueRef       ir_enter        = checkPresence ? LLVMBuildAnd(ir_builder, left.present, right.present, "") : nullptr;
	LLVMValueRef       ir_skipped      = ir_samePresence;
	LLVMValueRef       ir_length       = left.length;
	// Walk contiguous dimensions in one loop. A nullable row has its own tag and starts a new comparison.
	cloth::ResolvedType rt_element = type.element();
	const bool          rectangular = rows::supported(type);
	if (!rectangular)
		while (rt_element.array()) rt_element.suffixes.pop_back();
	const LLVMTypeRef ty_element = mf_functions.valueTypes.localType(rt_element);
	const LLVMTypeRef ty_offset  = LLVMTypeOf(ir_length);
	std::uint64_t     u64_extent = 0;
	if (growable::ownsBuffer(type)) {
		LLVMValueRef ir_sameLength = LLVMBuildICmp(ir_builder, LLVMIntEQ, left.length, right.length, "");
		if (rectangular) {
			for (unsigned i = 2; i < LLVMCountStructElementTypes(LLVMTypeOf(left.descriptor)) - 2; ++i) {
				const auto a = LLVMBuildExtractValue(ir_builder, left.descriptor, i, ""),
				           b = LLVMBuildExtractValue(ir_builder, right.descriptor, i, "");
				const LLVMValueRef known =
				        LLVMBuildAnd(ir_builder, LLVMBuildExtractValue(ir_builder, a, 1, ""), LLVMBuildExtractValue(ir_builder, b, 1, ""), "");
				const LLVMValueRef same = LLVMBuildICmp(ir_builder, LLVMIntEQ, LLVMBuildExtractValue(ir_builder, a, 0, ""),
				                                        LLVMBuildExtractValue(ir_builder, b, 0, ""), "");
				ir_sameLength =
				        LLVMBuildAnd(ir_builder, ir_sameLength, LLVMBuildOr(ir_builder, LLVMBuildNot(ir_builder, known, ""), same, ""), "");
			}
		}
		ir_skipped                       = ir_enter ? LLVMBuildSelect(ir_builder, ir_enter, ir_sameLength, ir_samePresence, "") : ir_sameLength;
		if (!left.address || !right.address) return ir_skipped;
		const LLVMValueRef ir_hasCells = LLVMBuildAnd(ir_builder, ir_sameLength, LLVMBuildIsNotNull(ir_builder, ir_length, ""), "");
		ir_enter                       = ir_enter ? LLVMBuildAnd(ir_builder, ir_enter, ir_hasCells, "") : ir_hasCells;
	} else {
		// Equality can have effects even when an element occupies zero bytes.
		u64_extent = 1;
		for (LLVMTypeRef row = mf_functions.valueTypes.localType(type); row != ty_element; row = LLVMGetElementType(row))
			u64_extent *= LLVMGetArrayLength2(row);
		if (!u64_extent) return ir_samePresence;
		ir_length = LLVMConstInt(ty_offset, u64_extent, false);
	}
	// A zero extent supplies the element stride for a runtime-sized buffer. The loop bound is its captured length.
	const LLVMTypeRef       ty_array   = LLVMArrayType2(ty_element, u64_extent);
	const LLVMBasicBlockRef bb_start   = LLVMGetInsertBlock(ir_builder);
	const LLVMBasicBlockRef bb_compare = appendBlock("array.equal.element");
	const LLVMBasicBlockRef bb_end     = appendBlock("array.equal.end");
	if (ir_enter) {
		LLVMBuildCondBr(ir_builder, ir_enter, bb_compare, bb_end);
	} else {
		LLVMBuildBr(ir_builder, bb_compare);
	}
	LLVMPositionBuilderAtEnd(ir_builder, bb_compare);
	const LLVMValueRef ir_offset = LLVMBuildPhi(ir_builder, ty_offset, "");
	const auto         cellAt    = [&] (const ArrayBuffer &buffer) {
		const LLVMTypeRef array = buffer.descriptor ? LLVMArrayType2(mf_functions.valueTypes.slotType(rt_element), u64_extent) : ty_array;
		return arrayElementAddress(array, buffer.address, ir_offset);
	};
	const LLVMValueRef ir_leftCell  = cellAt(left);
	const LLVMValueRef ir_rightCell = cellAt(right);
	LLVMValueRef       ir_equal     = nullptr;
	if (rectangular) {
		const auto rowAt = [&] (LLVMValueRef cell) -> ArrayBuffer {
			const LLVMValueRef descriptor = LLVMBuildLoad2(ir_builder, ty_element, cell, "");
			const auto         elements   = growable::elements(ir_builder, descriptor);
			return { .address    = elements.data,
				 .present    = LLVMConstAllOnes(LLVMTypeOf(left.present)),
				 .length     = elements.length,
				 .descriptor = descriptor };
		};
		ir_equal = equalArrayBuffers(rt_element, rowAt(ir_leftCell), rowAt(ir_rightCell), false, info, at);
	} else if (cloth::semantic::hasArrayShape(rt_element)) {
		const cloth::ResolvedType rt_row = rt_element.element();
		const LLVMTypeRef         ty_row = mf_functions.valueTypes.localType(rt_row);
		const auto                rowAt  = [&] (LLVMValueRef cell) -> ArrayBuffer {
                        return { .address = detail::nullable::payloadAddress(ir_builder, ty_row, cell),
				                 .present = sl_scalars.predicate(detail::nullable::loadPresence(ir_builder, cell)),
				                 .length  = LLVMConstInt(ty_offset, LLVMGetArrayLength2(ty_row), false) };
		};
		const ArrayBuffer ab_left = rowAt(ir_leftCell), ab_right = rowAt(ir_rightCell);
		ir_equal = equalArrayBuffers(rt_row, ab_left, ab_right, true, info, at);
	} else {
		const LLVMValueRef ir_left =
		        mf_functions.valueTypes.loadLocal(ir_builder, rt_element, ir_leftCell, left.descriptor ? StoragePlace::Slot : StoragePlace::Value);
		const LLVMValueRef ir_right =
		        mf_functions.valueTypes.loadLocal(ir_builder, rt_element, ir_rightCell, right.descriptor ? StoragePlace::Slot : StoragePlace::Value);
		if (info.elementEquality || info.nestedEqualityMayCall)
			ir_equal = compareValues({ .value = ir_left, .type = rt_element }, { .value = ir_right, .type = rt_element }, cloth::OEqual,
			                         info.elementEquality ? &*info.elementEquality : nullptr, false, at);
		else if ((rt_element.nullable() ? rt_element.element() : rt_element) == cloth::ResolvedType(cloth::KString))
			ir_equal = bl_builtins.equalText(ir_left, ir_right, rt_element.nullable());
		else if (mf_functions.program.isNumber(rt_element.nullable() ? rt_element.element() : rt_element))
			ir_equal = equalNumbers({ .handle = handleOrZero(ir_left, rt_element), .directSelf = false },
			                        { .handle = handleOrZero(ir_right, rt_element), .directSelf = false });
		else if ((rt_element.nullable() ? rt_element.element() : rt_element).objectReference())
			ir_equal = equalObjects({ .handle = handleOrZero(ir_left, rt_element), .directSelf = false },
			                        { .handle = handleOrZero(ir_right, rt_element), .directSelf = false }, rt_element.nullable(), true);
		else if (cloth::semantic::rangeEndpoint(rt_element))
			ir_equal = RangeValue::equalPackedIntegers(ir_builder, ir_left, ir_right, rt_element.nullable());
		else
			ir_equal = sl_scalars.compare(cloth::OEqual, ir_left, ir_right, rt_element);
	}
	const LLVMValueRef ir_next     = LLVMBuildAdd(ir_builder, ir_offset, LLVMConstInt(ty_offset, 1, false), "");
	LLVMValueRef       v_offsets[] = { LLVMConstNull(ty_offset), ir_next };
	LLVMBasicBlockRef  v_blocks[]  = { bb_start, LLVMGetInsertBlock(ir_builder) };
	LLVMAddIncoming(ir_offset, v_offsets, v_blocks, 2);
	const LLVMValueRef ir_more = LLVMBuildICmp(ir_builder, LLVMIntNE, ir_next, ir_length, "");
	LLVMBuildCondBr(ir_builder, LLVMBuildAnd(ir_builder, ir_equal, ir_more, ""), bb_compare, bb_end);
	LLVMPositionBuilderAtEnd(ir_builder, bb_end);
	if (!ir_enter) return ir_equal;
	const LLVMValueRef ir_result   = LLVMBuildPhi(ir_builder, LLVMTypeOf(ir_equal), "");
	LLVMValueRef       v_results[] = { ir_skipped, ir_equal };
	LLVMAddIncoming(ir_result, v_results, v_blocks, 2);
	return ir_result;
}

AddressUse FunctionLowering::arrayReadSlot (const cloth::Expression &index) const {
	if (dynamic_cast<const cloth::IntegerLiteral *>(&index) || namedLocal(index)) return AddressUse::Read;
	// A computed subscript can rebind the receiver before a read. Only an immutable slot is safe to borrow.
	return AddressUse::ReadOnly;
}

LLVMValueRef FunctionLowering::tryArrayAddress (const cloth::Expression &array, AddressUse use, ObjectAccess *owner, ReloadPointer *reload) {
	const auto &info = bf_body.expressions.at(&array);
	if (ir_self && dynamic_cast<const cloth::NameExpression *>(&array) && detail::isStoredField(info.symbol)) {
		if (use == AddressUse::ReadOnly) return nullptr;
		const LoweredValue field = selfField(*info.symbol);
		if (owner) *owner = field.owner;
		if (field.place == StoragePlace::Embedded)
			return info.types.front().nullable() ? nullptr : mf_functions.valueTypes.arrayData(ir_builder, field.type, field.operand);
		return field.type.nullable() && !info.types.front().nullable() ?
		               detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(field.type.element()), field.operand) :
		               field.operand;
	}
	if (const LoweredValue *lv_local = namedLocal(array)) {
		if (!permitsSlot(lv_local->storage, use)) return nullptr;
		if (owner) *owner = lv_local->owner;
		if (lv_local->type.nullable() && !bf_body.expressions.at(&array).types.front().nullable()) {
			const LLVMTypeRef ty_payload = mf_functions.valueTypes.slotType(lv_local->type.element());
			return detail::nullable::payloadAddress(ir_builder, ty_payload, lv_local->operand);
		}
		return lv_local->operand;
	}
	if (const auto *fa_field = dynamic_cast<const cloth::FieldAccessExpression *>(&array)) {
		const cloth::ExpressionInfo &ei_field = bf_body.expressions.at(&array);
		if (!detail::isStoredField(ei_field.symbol)) return nullptr;
		// A nullable field's tag and cells live in separate storage. Borrow the cells only after a presence proof.
		if (ei_field.types.front().nullable()) return nullptr;
		// Immutable structs are SSA values. Only an addressable root can lend its field buffer.
		const std::optional<LoweredValue> opt_field = lowerField(*fa_field, use == AddressUse::Write && !reload ? AddressUse::Borrow : use);
		if (!opt_field) return nullptr;
		if (owner) *owner = opt_field->owner;
		const auto bufferAt = [this, type = opt_field->type, place = opt_field->place] (LLVMValueRef slot) {
			if (type.nullable() && place == StoragePlace::Slot)
				return detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.slotType(type.element()), slot);
			return place == StoragePlace::Embedded ? mf_functions.valueTypes.arrayData(ir_builder, type, slot) : slot;
		};
		if (reload && opt_field->reload) *reload = [field = opt_field->reload, bufferAt] { return bufferAt(field().operand); };
		return bufferAt(opt_field->operand);
	}
	if (const auto *ie_row = dynamic_cast<const cloth::IndexExpression *>(&array)) {
		const cloth::ExpressionFacts &ef_facts = bf_body.expressions;
		const cloth::ExpressionInfo  &ei_row   = ef_facts.at(ie_row);
		// A nullable indexed row stores a descriptor beside its tag. Only a proven row lends its cell buffer.
		if (!ei_row.fallsThrough || ei_row.types.front().nullable()) return nullptr;
		ReloadPointer      parent;
		const LLVMValueRef ir_cell = tryIndexAddress(*ie_row, use, owner, reload ? &parent : nullptr);
		if (!ir_cell) return nullptr;
		const cloth::ResolvedType rt_element = ef_facts.at(ie_row->array.get()).types.front().element();
		const auto                bufferAt   = [this, rt_element] (LLVMValueRef cell) {
			return detail::arrayElementPlace(rt_element) == StoragePlace::Embedded ?
			               mf_functions.valueTypes.arrayData(ir_builder, rt_element, cell) :
			               cell;
		};
		if (parent) *reload = [parent, bufferAt] { return bufferAt(parent()); };
		return bufferAt(ir_cell);
	}
	return nullptr;
}

LLVMValueRef FunctionLowering::tryIndexAddress (const cloth::IndexExpression &index, AddressUse use, ObjectAccess *owner, ReloadPointer *reload) {
	const cloth::ExpressionFacts &ef_facts = bf_body.expressions;
	const cloth::ExpressionInfo  &ei_index = ef_facts.at(&index);
	if (!ei_index.fallsThrough || ei_index.indexed || !isBuiltinOperation(ei_index)) return nullptr;
	const cloth::ResolvedType &rt_array = ef_facts.at(index.array.get()).types.front();
	if (growable::supported(rt_array) && use == AddressUse::Write && reload) {
		const auto root = writableArray(*index.array);
		if (!root) return nullptr;
		const LLVMValueRef coordinate = lowerExpression(*index.index);
		if (!coordinate) return nullptr;
		if (owner) *owner = root->owner;
		const bool        unsignedIndex = ef_facts.at(index.index.get()).types.front().unsignedInteger();
		const LLVMTypeRef cell          = mf_functions.valueTypes.slotType(rt_array.element());
		*reload                         = [this, root = *root, rt_array, coordinate, unsignedIndex, cell] {
			checkOwner(root.owner);
			const auto   buffer = growable::elements(ir_builder, readValue(root, rt_array));
			LLVMValueRef offset = sl_scalars.checkedArrayIndex(coordinate, unsignedIndex, buffer.length);
			return LLVMBuildGEP2(ir_builder, cell, buffer.data, &offset, 1, "");
		};
		return (*reload)();
	}
	if (!rt_array.arrayExtent() || rows::supported(rt_array)) return nullptr;
	if (use == AddressUse::Read) use = arrayReadSlot(*index.index);
	ReloadPointer      parent;
	const LLVMValueRef ir_outer = tryArrayAddress(*index.array, use, owner, reload ? &parent : nullptr);
	if (!ir_outer) return nullptr;
	const LLVMTypeRef  ty_outer = mf_functions.valueTypes.slotType(rt_array);
	const LLVMValueRef offset   = lowerArrayOffset(*index.index, ty_outer);
	if (!offset) return nullptr;
	if (owner) checkOwner(*owner);
	if (parent) {
		*reload = [this, ty_outer, parent, offset] { return arrayElementAddress(ty_outer, parent(), offset); };
		return (*reload)();
	}
	return arrayElementAddress(ty_outer, ir_outer, offset);
}

LLVMValueRef FunctionLowering::lowerIndex (const cloth::IndexExpression &index, const cloth::ExpressionInfo &info) {
	const cloth::ExpressionInfo &ei_array = bf_body.expressions.at(index.array.get());
	if (!ei_array.fallsThrough) return lowerExpression(*index.array);
	if (growable::ownsBuffer(ei_array.types.front())) return lowerGrowableIndex(index, ei_array.types.front().element(), info.types.front());
	const AddressUse   use       = arrayReadSlot(*index.index);
	const LLVMValueRef ir_buffer = tryArrayAddress(*index.array, use);
	LLVMValueRef       ir_array  = ir_buffer ? nullptr : lowerExpression(*index.array);
	if (!ir_buffer && !ir_array) return nullptr;
	if (ir_array && use == AddressUse::ReadOnly) ir_array = snapshot(ei_array.types.front(), ir_array);
	const LLVMTypeRef  ty_array  = ir_buffer ? mf_functions.valueTypes.slotType(ei_array.types.front()) : LLVMTypeOf(ir_array);
	const LLVMValueRef ir_offset = lowerArrayOffset(*index.index, ty_array);
	if (!ir_offset) return nullptr;
	const cloth::ResolvedType rt_element = ei_array.types.front().element();
	if (ir_array && LLVMIsAConstantInt(ir_offset)) {
		const std::uint64_t u64_offset = LLVMConstIntGetZExtValue(ir_offset);
		if (u64_offset < LLVMGetArrayLength2(ty_array) && u64_offset <= UINT_MAX) {
			const LLVMValueRef ir_element = LLVMBuildExtractValue(ir_builder, ir_array, static_cast<unsigned>(u64_offset), "");
			return readValue({ .operand = ir_element, .type = rt_element, .storage = ValueStorage::Direct }, info.types.front());
		}
	}
	// Keep the receiver's value from before index evaluation, even if the index reassigns the local.
	const LLVMValueRef ir_slot    = ir_buffer ? ir_buffer : storeInEntrySlot(ir_array);
	const LLVMValueRef ir_address = arrayElementAddress(ty_array, ir_slot, ir_offset);
	if (!ir_buffer) {
		const LLVMValueRef ir_element = LLVMBuildLoad2(ir_builder, LLVMGetElementType(ty_array), ir_address, "");
		return readValue({ .operand = ir_element, .type = rt_element, .storage = ValueStorage::Direct }, info.types.front());
	}
	return readValue({ .operand = ir_address, .type = rt_element, .storage = ValueStorage::ReadOnlySlot, .place = detail::arrayElementPlace(rt_element) },
	                 info.types.front());
}

void FunctionLowering::assignArray (LLVMValueRef slot, const cloth::ResolvedType &type, LLVMValueRef value, LLVMValueRef witness) const {
	if (!growable::ownsBuffer(type)) return mf_functions.valueTypes.storeLocal(ir_builder, type, slot, value, StoragePlace::Value);
	const LLVMValueRef        fieldSlot  = slot;
	const bool                b_nullable = type.nullable();
	const cloth::ResolvedType rt_array   = b_nullable ? type.element() : type;
	if (b_nullable) {
		const LLVMValueRef ir_present = detail::nullable::presence(ir_builder, value);
		LLVMBuildStore(ir_builder, ir_present, slot);
		slot  = detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.localType(rt_array), slot);
		value = detail::nullable::payload(ir_builder, value);
		value = LLVMBuildSelect(ir_builder, sl_scalars.predicate(ir_present), value, LLVMConstNull(LLVMTypeOf(value)), "");
	}
	if (rows::supported(rt_array)) {
		const auto layout = rows::layout(mf_functions.module, mf_functions.program, rt_array);
		rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_assign",
		           { slot, storeInEntrySlot(value), layout.rank, layout.stride, layout.alignment });
	} else {
		const growable::Elements elements = growable::elements(ir_builder, value);
		growable::assign(ir_builder, mf_functions.module, slot, elements.data, elements.length, mf_functions.valueTypes.cellLayout(rt_array.element()),
		                 mf_functions.valueTypes.cellOperations(rt_array.element()));
	}
	if (witness) mf_functions.valueTypes.updateGrowableWitness(ir_builder, type, fieldSlot, witness);
}

LLVMValueRef FunctionLowering::allocateArrayOwner (const cloth::ResolvedType &type, ArrayLifetimes::Kind kind) {
	const auto array = type.nullable() ? type.element() : type;
	if (!growable::supported(array) || mf_functions.valueTypes.cellOperations(array.element()))
		return al_arrays.own(mf_functions.valueTypes.localType(type), kind, false, mf_functions.valueTypes.bufferDisposer(type));
	const bool        b_nullable    = type.nullable();
	const LLVMTypeRef ty_descriptor = mf_functions.valueTypes.localType(b_nullable ? type.element() : type);
	return al_arrays.own(ty_descriptor, kind, b_nullable);
}

LLVMValueRef FunctionLowering::ownArray (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind) {
	const LLVMValueRef ir_slot = allocateArrayOwner(type, kind);
	assignArray(ir_slot, type, value);
	return ir_slot;
}

LLVMValueRef FunctionLowering::lowerGrowableIndex (const cloth::IndexExpression &index, const cloth::ResolvedType &element, const cloth::ResolvedType &view) {
	const ArrayBuffer  elements = lowerArrayBuffer(*index.array, arrayReadSlot(*index.index));
	const LLVMValueRef ir_index = lowerExpression(*index.index);
	if (!ir_index) return nullptr;
	const cloth::ResolvedType &rt_index   = bf_body.expressions.at(index.index.get()).types.front();
	LLVMValueRef               ir_offset  = sl_scalars.checkedArrayIndex(ir_index, rt_index.unsignedInteger(), elements.length);
	const auto                 stored     = element.array() ? rows::openType(element) : element;
	const LLVMTypeRef          ty_element = mf_functions.valueTypes.slotType(stored);
	const LLVMValueRef         ir_cell    = LLVMBuildGEP2(ir_builder, ty_element, elements.address, &ir_offset, 1, "");
	if (element.array()) return convertValue(LLVMBuildLoad2(ir_builder, ty_element, ir_cell, ""), stored, view, index);
	return readValue({ .operand = ir_cell, .type = element, .storage = ValueStorage::ReadOnlySlot }, view);
}

std::optional<LoweredValue> FunctionLowering::writableArray (const cloth::Expression &array) {
	if (const auto *local = namedLocal(array); local && local->storage == ValueStorage::MutableSlot) return *local;
	if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&array)) return lowerField(*field, AddressUse::Write);
	const auto &info = bf_body.expressions.at(&array);
	if (ir_self && dynamic_cast<const cloth::NameExpression *>(&array) && detail::isStoredField(info.symbol)) return selfField(*info.symbol);
	return std::nullopt;
}

const cloth::Expression &FunctionLowering::indexRoot (const cloth::Expression &expression, std::vector<const cloth::IndexExpression *> &path) const {
	const cloth::Expression *base = &expression;
	while (const auto *index = dynamic_cast<const cloth::IndexExpression *>(base)) {
		const auto &receiver = bf_body.expressions.at(index->array.get());
		if (receiver.types.empty() || !receiver.types.front().array()) break;
		path.push_back(index);
		base = index->array.get();
	}
	return *base;
}

LLVMValueRef FunctionLowering::lowerArrayMutation (const cloth::MemberCallExpression &call, cloth::ArrayMutation operation) {
	const cloth::ExpressionInfo &ei_receiver = bf_body.expressions.at(call.receiver.get());
	if (!ei_receiver.fallsThrough) return lowerExpression(*call.receiver);
	const cloth::ResolvedType &rt_array = ei_receiver.types.front();
	if (!growable::ownsBuffer(rt_array))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering does not support this array mutation",
		                           { { .span = call.getSpan(), .text = "unsupported array mutation" } });
	if (operation == cloth::ArrayMutation::Reserve) {
		std::vector<const cloth::IndexExpression *> path;
		const auto                                 &base = indexRoot(*call.receiver, path);
		if (!path.empty() && rows::supported(bf_body.expressions.at(&base).types.front())) {
			if (const auto root = writableArray(base)) {
				std::vector<LLVMValueRef> offsets;
				if (!rowOffsets(*root, path, offsets)) return nullptr;
				const LLVMValueRef count = lowerAs(*call.suppliedArguments.front().expression, cloth::ResolvedType(cloth::KUsize));
				if (!count) return nullptr;
				const LLVMValueRef slot = rowAddress(*root, offsets);
				if (rows::supported(rt_array)) {
					const auto layout = rows::layout(mf_functions.module, mf_functions.program, rt_array);
					rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_reserve", { slot, count, layout.rank });
				} else {
					growable::reserve(ir_builder, mf_functions.module, slot, count, mf_functions.valueTypes.cellLayout(rt_array.element()));
				}
				return nullptr;
			}
		}
	}
	const auto lv_local    = writableArray(*call.receiver);
	const auto payloadSlot = [&] (LLVMValueRef slot) {
		return lv_local->type.nullable() ? detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.localType(rt_array), slot) : slot;
	};
	LLVMValueRef              ir_slot    = lv_local && lv_local->storage == ValueStorage::MutableSlot ?
	                                               payloadSlot(lv_local->operand) :
	                                               ownArray(rt_array, lowerExpression(*call.receiver), ArrayLifetimes::Kind::Temporary);
	const cloth::ResolvedType rt_element = rt_array.element();
	const cloth::ResolvedType rt_word(cloth::KUsize);
	const LLVMModuleRef       mod_module = mf_functions.module;
	const auto                argument   = [&] (std::size_t index, const cloth::ResolvedType &type) {
		const LLVMValueRef value = lowerAs(*call.suppliedArguments[index].expression, type);
		if (value && index + 1 == call.suppliedArguments.size() && lv_local) {
			if (lv_local->owner.permission || bf_body.expressions.at(&call).receiverChecks.atAccess) checkOwner(lv_local->owner);
			if (lv_local->reload) ir_slot = payloadSlot(lv_local->address().operand);
		}
		return value;
	};
	LLVMValueRef result = nullptr;
	if (rows::supported(rt_array)) {
		const auto layout  = rows::layout(mod_module, mf_functions.program, rt_array);
		const auto rowType = rows::openType(rt_element);
		switch (operation) {
		case cloth::ArrayMutation::Append:
		case cloth::ArrayMutation::Insert: {
			const bool   insert = operation == cloth::ArrayMutation::Insert;
			LLVMValueRef index  = insert ? argument(0, rt_word) : nullptr;
			if (insert && !index) return nullptr;
			const LLVMValueRef row = argument(insert ? 1 : 0, rowType);
			if (!row) return nullptr;
			if (!insert)
				index = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(rt_array), ir_slot, ""))
				                .length;
			rows::call(ir_builder, mod_module, "cloth_rt_rows_insert",
			           { ir_slot, index, storeInEntrySlot(row), layout.rank, layout.stride, layout.alignment });
			break;
		}
		case cloth::ArrayMutation::RemoveAt: {
			const LLVMValueRef index = argument(0, rt_word);
			if (!index) return nullptr;
			const LLVMValueRef removed = allocateArrayOwner(rowType, ArrayLifetimes::Kind::Temporary);
			rows::call(ir_builder, mod_module, "cloth_rt_rows_remove", { ir_slot, index, removed, layout.rank });
			result = convertValue(LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(rowType), removed, ""), rowType, rt_element, call);
			break;
		}
		case cloth::ArrayMutation::Clear:
			rows::call(ir_builder, mod_module, "cloth_rt_rows_clear", { ir_slot, layout.rank });
			break;
		case cloth::ArrayMutation::Reserve:
			if (const LLVMValueRef count = argument(0, rt_word))
				rows::call(ir_builder, mod_module, "cloth_rt_rows_reserve", { ir_slot, count, layout.rank });
			return nullptr;
		}
	} else {
		const cloth::StorageLayout sl_cell = mf_functions.valueTypes.cellLayout(rt_element);
		switch (operation) {
		case cloth::ArrayMutation::Append: {
			const LLVMValueRef ir_cell = argument(0, rt_element);
			if (!ir_cell) return nullptr;
			growable::append(ir_builder, mod_module, ir_slot, mf_functions.valueTypes.prepareCell(ir_builder, rt_element, ir_cell), sl_cell);
			break;
		}
		case cloth::ArrayMutation::Insert: {
			const LLVMValueRef ir_index = argument(0, rt_word);
			if (!ir_index) return nullptr;
			const LLVMValueRef ir_cell = argument(1, rt_element);
			if (!ir_cell) return nullptr;
			growable::insert(ir_builder, mod_module, ir_slot, ir_index, mf_functions.valueTypes.prepareCell(ir_builder, rt_element, ir_cell),
			                 sl_cell);
			break;
		}
		case cloth::ArrayMutation::RemoveAt: {
			const LLVMValueRef ir_index = argument(0, rt_word);
			if (!ir_index) return nullptr;
			const LLVMValueRef removed = detail::allocateEntrySlot(ir_builder, mf_functions.valueTypes.slotType(rt_element));
			growable::removeAt(ir_builder, mod_module, ir_slot, ir_index, removed, sl_cell);
			result = adoptResults(mf_functions.valueTypes.takeCell(ir_builder, rt_element, removed), std::span(&rt_element, 1));
			break;
		}
		case cloth::ArrayMutation::Clear:
			growable::clear(ir_builder, mod_module, ir_slot, mf_functions.valueTypes.cellOperations(rt_element));
			break;
		case cloth::ArrayMutation::Reserve:
			if (const LLVMValueRef ir_minimum = argument(0, rt_word)) growable::reserve(ir_builder, mod_module, ir_slot, ir_minimum, sl_cell);
			return nullptr;
		}
	}
	if (lv_local && lv_local->witness) {
		const SlotAddress field = lv_local->address();
		mf_functions.valueTypes.updateGrowableWitness(ir_builder, lv_local->type, field.operand, field.witness);
	}
	return result;
}

LLVMValueRef FunctionLowering::lowerStructLiteral (const cloth::StructLiteral &literal, const cloth::ExpressionInfo &info) {
	const cloth::CheckedProgram &cp_program = mf_functions.program;
	if (!info.fallsThrough) return lowerUntilExit(literal.fields);
	const cloth::ResolvedType &rt_struct = info.types.front();
	const LLVMTypeRef          ty_struct = mf_functions.valueTypes.localType(rt_struct);
	if (!ty_struct) {
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported storage type for every struct field",
		                           { { .span = literal.getSpan(), .text = "unsupported struct literal" } });
	}
	const cloth::StructLayout &sl_layout = cp_program.structLayouts.at(rt_struct);
	LLVMValueRef               ir_struct = LLVMConstNull(ty_struct);
	for (std::size_t st_index = 0; st_index < literal.fields.size(); ++st_index) {
		const auto        &field    = sl_layout.fields.at(st_index).type;
		const LLVMValueRef ir_field = snapshot(field, lowerAs(*literal.fields[st_index], field));
		ir_struct = mf_functions.valueTypes.insertStructField(ir_builder, rt_struct, ir_struct, static_cast<unsigned>(st_index), ir_field);
	}
	return ir_struct;
}

std::optional<LoweredValue> FunctionLowering::lowerField (const cloth::FieldAccessExpression &field, std::optional<AddressUse> addressUse) {
	struct FieldStep {
		const cloth::ResolvedType &owner;
		LLVMTypeRef                storage;
		unsigned                   index;
		const cloth::ResolvedType &type;
	};

	const cloth::CheckedProgram &cp_program = mf_functions.program;
	const auto                  &info       = bf_body.expressions.at(&field);
	if (info.symbol && info.symbol->classFieldIndex) {
		if (addressUse == AddressUse::ReadOnly) return std::nullopt;
		const LLVMValueRef handle = lowerExpression(*field.receiver);
		if (!handle) return std::nullopt;
		return objectField(*info.symbol, { .handle = handle, .directSelf = bf_body.isDirectReceiver(*field.receiver) },
		                   &bf_body.expressions.at(field.receiver.get()).types.front());
	}
	ObjectAccess             object;
	const cloth::Expression *e_root = &field;
	std::vector<FieldStep>   v_path;
	while (const auto *fa_step = dynamic_cast<const cloth::FieldAccessExpression *>(e_root)) {
		e_root                                   = fa_step->receiver.get();
		const cloth::ExpressionInfo &ei_receiver = bf_body.expressions.at(e_root);
		if (!ei_receiver.fallsThrough) {
			if (!addressUse) lowerExpression(*e_root);
			return std::nullopt;
		}
		const cloth::Symbol *sym_field = bf_body.expressions.at(fa_step).symbol;
		const LLVMTypeRef ty_struct = ei_receiver.resultKind() == cloth::ResultKind::Single ? mf_functions.valueTypes.get(ei_receiver.types.front()) :
		                                                                                      nullptr;
		if (!sym_field || !std::holds_alternative<const cloth::StructFieldDeclaration *>(sym_field->declaration) || !ty_struct) {
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a struct field with a supported storage type",
			                           { { .span = fa_step->getSpan(), .text = "unsupported field access" } });
		}
		const cloth::StructLayout &sl_layout = cp_program.structLayouts.at(ei_receiver.types.front());
		const unsigned u_index = LLVMElementAtOffset(LLVMGetModuleDataLayout(mf_functions.module), ty_struct, sl_layout.fieldOffsets.at(sym_field));
		v_path.push_back({ .owner = ei_receiver.types.front(), .storage = ty_struct, .index = u_index, .type = sl_layout.fields[u_index].type });
		if (!ei_receiver.symbol || !std::holds_alternative<const cloth::StructFieldDeclaration *>(ei_receiver.symbol->declaration)) break;
	}

	const auto *ie_root = dynamic_cast<const cloth::IndexExpression *>(e_root);
	// A read may project a single field when its index leaves the receiver intact.
	ReloadPointer               reload;
	LLVMValueRef                ir_operand = ie_root ? tryIndexAddress(*ie_root, addressUse.value_or(AddressUse::Read), &object, &reload) : nullptr;
	ValueStorage                vs_storage = ValueStorage::Direct;
	bool                        b_nullable = false;
	std::optional<LoweredValue> rootField;
	const auto                 &rootInfo = bf_body.expressions.at(e_root);
	if (detail::isStoredField(rootInfo.symbol)) {
		if (addressUse == AddressUse::ReadOnly) return std::nullopt;
		if (const auto *root = dynamic_cast<const cloth::FieldAccessExpression *>(e_root)) {
			if (auto storage = lowerField(*root, addressUse)) rootField.emplace(*storage);
		} else if (ir_self && dynamic_cast<const cloth::NameExpression *>(e_root)) {
			rootField.emplace(selfField(*rootInfo.symbol));
		}
	}
	if (const LoweredValue *lv_root = rootField ? &*rootField : namedLocal(*e_root)) {
		object = lv_root->owner;
		if (object.permission) checkOwner(object);
		if (addressUse && !permitsSlot(lv_root->storage, *addressUse)) return std::nullopt;
		vs_storage = lv_root->storage;
		ir_operand = lv_root->operand;
		b_nullable = lv_root->type.nullable();
		if (lv_root->reload) reload = [root = lv_root->reload] { return root().operand; };
	} else if (ir_operand) {
		vs_storage = addressUse == AddressUse::Write || addressUse == AddressUse::Borrow ? ValueStorage::MutableSlot : ValueStorage::ReadOnlySlot;
		b_nullable = bf_body.expressions.at(ie_root->array.get()).types.front().element().nullable();
	} else {
		if (addressUse) return std::nullopt;
		ir_operand = lowerExpression(*e_root);
	}
	const bool                 b_address = vs_storage != ValueStorage::Direct;
	const cloth::ResolvedType &rt_field  = v_path.front().type;
	const auto                 project   = [this, path = std::move(v_path), b_address, b_nullable] (LLVMValueRef operand) {
		LLVMValueRef ir_witness = nullptr;
		bool         nullable   = b_nullable;
		for (const FieldStep &fs_step : std::views::reverse(path)) {
			// A presence proof exposes the payload inside the nullable receiver's storage.
			if (nullable)
				operand = b_address ? detail::nullable::payloadAddress(ir_builder, fs_step.storage, operand) :
				                      detail::nullable::payload(ir_builder, operand);
			if (b_address && fs_step.type.nullable() && fs_step.type.element().array())
				ir_witness = mf_functions.valueTypes.arrayFieldWitness(ir_builder, fs_step.owner, operand, fs_step.index);
			operand  = b_address ? LLVMBuildStructGEP2(ir_builder, fs_step.storage, operand, fs_step.index, "") :
			                       LLVMBuildExtractValue(ir_builder, operand, fs_step.index, "");
			nullable = fs_step.type.nullable();
		}
		const auto &type = path.front().type;
		if (b_address && type.arrayExtent() && !rows::supported(type)) operand = mf_functions.valueTypes.arrayData(ir_builder, type, operand);
		return SlotAddress{ .operand = operand, .witness = ir_witness };
	};
	const SlotAddress first = project(ir_operand);
	LoweredValue      result{ .operand = first.operand,
		                  .type    = rt_field,
		                  .storage = vs_storage,
		                  .place   = first.witness ? StoragePlace::Embedded : StoragePlace::Slot,
		                  .witness = first.witness,
		                  .owner   = object };
	if (reload) result.reload = [project, reload] { return project(reload()); };
	return result;
}

LLVMValueRef FunctionLowering::lowerContextOperand (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context,
                                                    LLVMValueRef evaluated, bool check) {
	if (context) return lowerUnaryOperator(source, *context, evaluated, check);
	return evaluated ? evaluated : lowerExpression(source);
}

LLVMValueRef FunctionLowering::lowerLogical (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
	const bool b_and = binary.op.getOperator() == cloth::OAnd;
	left             = lowerContextOperand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments);
	if (!left) return nullptr;
	const auto right = [&] { return lowerContextOperand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess); };
	// When the whole expression transfers control, there is no short-circuit path past the right operand.
	if (!info.fallsThrough) return right();
	LLVMBasicBlockRef       bb_left  = LLVMGetInsertBlock(ir_builder);
	LLVMBasicBlockRef       bb_right = appendBlock("logical.rhs");
	const LLVMBasicBlockRef bb_end   = appendBlock("logical.end");
	LLVMBuildCondBr(ir_builder, sl_scalars.predicate(left), b_and ? bb_right : bb_end, b_and ? bb_end : bb_right);
	LLVMPositionBuilderAtEnd(ir_builder, bb_right);
	LLVMValueRef ir_right = right();
	if (!ir_right) {
		LLVMPositionBuilderAtEnd(ir_builder, bb_end);
		return left;
	}
	bb_right = LLVMGetInsertBlock(ir_builder);
	LLVMBuildBr(ir_builder, bb_end);
	LLVMPositionBuilderAtEnd(ir_builder, bb_end);
	const LLVMValueRef ir_result = LLVMBuildPhi(ir_builder, LLVMTypeOf(left), "");
	LLVMAddIncoming(ir_result, &left, &bb_left, 1);
	LLVMAddIncoming(ir_result, &ir_right, &bb_right, 1);
	return ir_result;
}

LLVMValueRef FunctionLowering::lowerGuardedAccess (const cloth::GuardedAccessExpression &access, const cloth::ResolvedType *result) {
	const cloth::Expression     &e_receiver  = *access.getReceiver();
	const cloth::ExpressionInfo &ei_receiver = bf_body.expressions.at(&e_receiver);
	if (!ei_receiver.fallsThrough) return lowerExpression(e_receiver);
	const auto       &sourceType = ei_receiver.types.front();
	const auto       &layouts    = mf_functions.program.structLayouts;
	const auto        layout     = layouts.find(sourceType.nullable() ? sourceType.element() : sourceType);
	const auto        place      = layout == layouts.end() ? std::nullopt : structPlace(e_receiver);
	LLVMValueRef      ir_payload = place ? readValue(*place, sourceType) : lowerExpression(e_receiver);
	const LLVMTypeRef ty_result  = result ? mf_functions.valueTypes.localType(*result) : nullptr;
	if (result && !ty_result)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported result type for guarded access",
		                           { { .span = access.getSpan(), .text = "unsupported guarded result" } });

	const LLVMBasicBlockRef bb_source = LLVMGetInsertBlock(ir_builder);
	LLVMBasicBlockRef       bb_end    = nullptr;
	if (ei_receiver.types.front().nullable()) {
		const LLVMBasicBlockRef bb_present = appendBlock("guard.present");
		bb_end                             = appendBlock("guard.end");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(detail::nullable::presence(ir_builder, ir_payload)), bb_present, bb_end);
		LLVMPositionBuilderAtEnd(ir_builder, bb_present);
		ir_payload = detail::nullable::payload(ir_builder, ir_payload);
	}
	if (place) {
		LLVMValueRef address = place->operand;
		if (sourceType.nullable()) address = detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.get(layout->first), address);
		m_guardedPlaces.emplace(access.payload.get(),
		                        LoweredValue{ .operand = address, .type = layout->first, .storage = ValueStorage::MutableSlot, .owner = place->owner });
	}
	// The checked continuation reads this payload, including when it starts another guard.
	m_guardedPayloads.emplace(access.payload.get(), ir_payload);
	const LLVMValueRef ir_present = result ? lowerAs(*access.continuation, *result) : lowerExpression(*access.continuation);
	m_guardedPayloads.erase(access.payload.get());
	m_guardedPlaces.erase(access.payload.get());
	if (!bb_end) return ir_present;

	const LLVMBasicBlockRef bb_exit     = LLVMGetInsertBlock(ir_builder);
	const bool              b_continues = bf_body.expressions.at(access.continuation.get()).fallsThrough;
	if (b_continues) LLVMBuildBr(ir_builder, bb_end);
	LLVMPositionBuilderAtEnd(ir_builder, bb_end);
	if (!ty_result) return nullptr;
	const LLVMValueRef ir_absent = LLVMConstNull(ty_result);
	if (!b_continues) return ir_absent;
	const LLVMValueRef ir_result  = LLVMBuildPhi(ir_builder, ty_result, "");
	LLVMValueRef       v_values[] = { ir_absent, ir_present };
	LLVMBasicBlockRef  v_blocks[] = { bb_source, bb_exit };
	LLVMAddIncoming(ir_result, v_values, v_blocks, 2);
	return ir_result;
}

LLVMValueRef FunctionLowering::lowerNullableFallback (const cloth::ElvisExpression &expression, const cloth::ResolvedType &result) {
	if (dynamic_cast<const cloth::NullLiteral *>(expression.left.get())) return lowerAs(*expression.fallback, result);
	const cloth::ResolvedType &rt_left = bf_body.expressions.at(expression.left.get()).types.front();
	const LLVMValueRef         ir_left = lowerExpression(*expression.left);
	if (!rt_left.nullable()) return convertValue(ir_left, rt_left, result, *expression.left);
	const LLVMValueRef      ir_present = result.nullable() ? ir_left : detail::nullable::payload(ir_builder, ir_left);
	const LLVMBasicBlockRef bb_left    = LLVMGetInsertBlock(ir_builder);
	const LLVMBasicBlockRef bb_missing = appendBlock("nullable.fallback");
	const LLVMBasicBlockRef bb_end     = appendBlock("nullable.end");
	LLVMBuildCondBr(ir_builder, sl_scalars.predicate(detail::nullable::presence(ir_builder, ir_left)), bb_end, bb_missing);
	LLVMPositionBuilderAtEnd(ir_builder, bb_missing);
	LLVMValueRef      ir_fallback = lowerAs(*expression.fallback, result);
	LLVMBasicBlockRef bb_exit     = LLVMGetInsertBlock(ir_builder);
	if (ir_fallback) LLVMBuildBr(ir_builder, bb_end);
	LLVMPositionBuilderAtEnd(ir_builder, bb_end);
	if (!ir_fallback) return ir_present;
	const LLVMValueRef ir_result  = LLVMBuildPhi(ir_builder, LLVMTypeOf(ir_present), "");
	LLVMValueRef       v_values[] = { ir_present, ir_fallback };
	LLVMBasicBlockRef  v_blocks[] = { bb_left, bb_exit };
	LLVMAddIncoming(ir_result, v_values, v_blocks, 2);
	return ir_result;
}

LLVMValueRef FunctionLowering::rangeContains (const RangeValue &range, LLVMValueRef value, const cloth::ResolvedType &type) const {
	const LLVMValueRef ir_lower = sl_scalars.compare(cloth::OLessEqual, range.start, value, type);
	const LLVMValueRef ir_upper = sl_scalars.withinRangeEnd(value, range.end, range.inclusive, type);
	return LLVMBuildAnd(ir_builder, ir_lower, ir_upper, "");
}

LLVMValueRef FunctionLowering::lowerRangeMembership (const cloth::BinaryExpression &binary) {
	const cloth::ExpressionFacts &ef_facts      = bf_body.expressions;
	const cloth::ResolvedType    &rt_left       = ef_facts.at(binary.left.get()).types.front();
	const bool                    b_rangeOnLeft = cloth::semantic::rangeEndpoint(rt_left) != nullptr;
	const cloth::ResolvedType    &rt_member     = b_rangeOnLeft ? ef_facts.at(binary.right.get()).types.front() : rt_left;
	// Equality permits either order. Evaluate the member on its written side of the range.
	LLVMValueRef     ir_value = b_rangeOnLeft ? nullptr : lowerExpression(*binary.left);
	const RangeValue range    = lowerRange(b_rangeOnLeft ? *binary.left : *binary.right, rt_member);
	if (b_rangeOnLeft) ir_value = lowerExpression(*binary.right);
	const LLVMValueRef ir_member = rangeContains(range, ir_value, rt_member);
	return sl_scalars.boolean(binary.op.getOperator() == cloth::ONotEqual ? LLVMBuildNot(ir_builder, ir_member, "") : ir_member);
}

LLVMValueRef FunctionLowering::lowerBinary (const cloth::BinaryExpression &binary, LLVMValueRef left) {
	const cloth::ExpressionFacts &ef_facts  = bf_body.expressions;
	const cloth::ExpressionInfo  &ei_binary = ef_facts.at(&binary);
	const cloth::Operator         o_op      = binary.op.getOperator();
	if (ei_binary.shortCircuit) return lowerLogical(binary, ei_binary, left);
	if (cloth::isEquality(o_op) && ei_binary.fallsThrough && !ei_binary.range && !ei_binary.symbol && !ei_binary.argumentContract && !ei_binary.dispatch)
		return lowerBuiltinEquality(binary, ei_binary, left);
	if (ei_binary.leftContext || ei_binary.rightContext || (ei_binary.symbol && ei_binary.symbol->kind == cloth::SymbolKind::Operator))
		return lowerSelectedBinary(binary, ei_binary, left);
	if (ei_binary.range && isBuiltinOperation(ei_binary)) {
		switch (*ei_binary.range) {
		case cloth::RangeOperation::Construct: {
			const cloth::ResolvedType *rt_endpoint = cloth::semantic::rangeEndpoint(ei_binary.types.front());
			if (rt_endpoint) return lowerRangeBounds(binary, *rt_endpoint).pack(ir_builder);
			break;
		}
		case cloth::RangeOperation::Membership:
			return lowerRangeMembership(binary);
		case cloth::RangeOperation::Equal: {
			const cloth::ResolvedType &rt_left     = ef_facts.at(binary.left.get()).types.front();
			const cloth::ResolvedType &rt_right    = ef_facts.at(binary.right.get()).types.front();
			const cloth::ResolvedType *rt_endpoint = cloth::semantic::rangeEndpoint(rt_left);
			if (!rt_endpoint || !rt_endpoint->integer()) break;
			LLVMValueRef ir_equal = nullptr;
			if (rt_left.nullable() || rt_right.nullable()) {
				const cloth::ResolvedType &rt_nullable = rt_left.nullable() ? rt_left : rt_right;
				const LLVMValueRef         ir_left     = lowerAs(*binary.left, rt_nullable);
				const LLVMValueRef         ir_right    = lowerAs(*binary.right, rt_nullable);
				ir_equal                               = RangeValue::equalPackedIntegers(ir_builder, ir_left, ir_right, true);
			} else {
				const RangeValue range_left  = lowerRange(*binary.left, *rt_endpoint);
				const RangeValue range_right = lowerRange(*binary.right, *rt_endpoint);
				ir_equal                     = range_left.equalIntegers(ir_builder, range_right);
			}
			return sl_scalars.boolean(o_op == cloth::ONotEqual ? LLVMBuildNot(ir_builder, ir_equal, "") : ir_equal);
		}
		}
	}
	if (isBuiltinOperation(ei_binary) && !ei_binary.range) {
		const cloth::ExpressionInfo &ei_left = ef_facts.at(binary.left.get());
		if (!ei_binary.fallsThrough) {
			// The checker can record an exit before it selects an operand type for the operation.
			if (!left) lowerExpression(*binary.left);
			if (ei_left.fallsThrough) lowerExpression(*binary.right);
			return nullptr;
		}
		const cloth::ExpressionInfo &ei_right = ef_facts.at(binary.right.get());
		if ((!cloth::isComparison(o_op) || ei_binary.comparisonType) && ei_binary.resultKind() == cloth::ResultKind::Single &&
		    ei_left.resultKind() == cloth::ResultKind::Single && ei_right.resultKind() == cloth::ResultKind::Single &&
		    sl_scalars.type(ei_left.types.front()) && sl_scalars.type(ei_right.types.front())) {
			const cloth::ResolvedType &rt_operand = ei_binary.comparisonType ? *ei_binary.comparisonType : ei_binary.types.front();
			const LLVMValueRef         ir_left    = lowerAs(*binary.left, rt_operand, left);
			const LLVMValueRef         ir_right   = lowerAs(*binary.right, rt_operand);
			return sl_scalars.binary(o_op, ir_left, ir_right, rt_operand);
		}
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering,
	                           std::format("LLVM lowering does not support binary operator '{}' for these operands", binary.op.getLexeme()),
	                           { { .span = binary.getSpan(), .text = "unsupported binary expression" } });
}

LLVMValueRef FunctionLowering::lowerBuiltinEquality (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
	const auto typeOf = [&] (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context) -> const cloth::ResolvedType & {
		return context ? mf_functions.signature(*context->symbol, context->instance).returns.front() : bf_body.expressions.at(&source).types.front();
	};
	const auto &leftType = typeOf(*binary.left, info.leftContext), &rightType = typeOf(*binary.right, info.rightContext);
	const auto  op          = binary.op.getOperator();
	const auto  equalResult = [&] (LLVMValueRef same) { return sl_scalars.boolean(op == cloth::ONotEqual ? LLVMBuildNot(ir_builder, same, "") : same); };
	if (const LLVMValueRef same = tryLowerArrayEquality(binary, left, leftType, rightType)) return equalResult(same);

	// Evaluate each context on its written side. A context result does not inherit self's access during destruction.
	LLVMValueRef lhs = lowerContextOperand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments);
	if (info.structEquality) lhs = snapshot(leftType, lhs);
	const LLVMValueRef rhs = lowerContextOperand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess);
	if (info.structEquality)
		return sl_scalars.boolean(compareValues({ .value = lhs, .type = leftType }, { .value = rhs, .type = rightType }, op, &*info.structEquality,
		                                        op == cloth::ONotEqual, binary));
	const bool directLeft  = !info.leftContext && bf_body.isDirectReceiver(*binary.left),
	           directRight = !info.rightContext && bf_body.isDirectReceiver(*binary.right);
	if (info.callsClassEquality)
		return sl_scalars.boolean(compareValues({ .value = lhs, .type = leftType }, { .value = rhs, .type = rightType }, op, nullptr, false, binary,
		                                        directLeft, directRight));

	const cloth::ResolvedType null(cloth::KNull), string(cloth::KString);
	if (leftType == null || rightType == null) {
		const auto        &peerType = leftType == null ? rightType : leftType;
		const LLVMValueRef peer     = leftType == null ? rhs : lhs;
		if (peerType.nullable()) return equalResult(LLVMBuildIsNull(ir_builder, detail::nullable::presence(ir_builder, peer), ""));
		return equalResult(LLVMConstInt(LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module)), peerType == null, false));
	}
	const auto leftPayload = leftType.nullable() ? leftType.element() : leftType, rightPayload = rightType.nullable() ? rightType.element() : rightType;
	if (leftPayload == string && rightPayload == string) {
		const auto        &type = rightType.nullable() ? rightType : leftType;
		const LLVMValueRef a = convertValue(lhs, leftType, type, *binary.left), b = convertValue(rhs, rightType, type, *binary.right);
		return equalResult(bl_builtins.equalText(a, b, type.nullable()));
	}
	if (mf_functions.program.isNumber(leftPayload) || mf_functions.program.isNumber(rightPayload)) {
		const auto &number = mf_functions.program.isNumber(leftPayload) ? leftPayload : rightPayload;
		const auto  handle = [&] (LLVMValueRef value, const cloth::ResolvedType &source, const cloth::Expression &at) {
			auto destination = number;
			if (source.nullable()) destination.suffixes.emplace_back(cloth::toString(cloth::OQuestion));
			return handleOrZero(convertValue(value, source, destination, at), destination);
		};
		return equalResult(equalNumbers({ .handle = handle(lhs, leftType, *binary.left), .directSelf = directLeft },
		                                { .handle = handle(rhs, rightType, *binary.right), .directSelf = directRight }));
	}
	if (leftPayload.objectReference() && rightPayload.objectReference()) {
		const bool optional = leftType.nullable() || rightType.nullable();
		const bool check    = (op != cloth::OIdentity || info.checkedIdentity) && (info.receiverChecks.atAccess || optional);
		return equalResult(equalObjects({ .handle = handleOrZero(lhs, leftType), .directSelf = directLeft },
		                                { .handle = handleOrZero(rhs, rightType), .directSelf = directRight }, optional, check));
	}
	if (info.booleanEquality || info.comparisonType) {
		const cloth::ResolvedType type = info.comparisonType.value_or(cloth::ResolvedType(cloth::KBoolean));
		if (sl_scalars.type(type.nullable() ? type.element() : type)) {
			const LLVMValueRef a = convertValue(lhs, leftType, type, *binary.left), b = convertValue(rhs, rightType, type, *binary.right);
			return sl_scalars.binary(op, a, b, type);
		}
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering,
	                           std::format("LLVM lowering does not support binary operator '{}' for these operands", binary.op.getLexeme()),
	                           { { .span = binary.getSpan(), .text = "unsupported binary expression" } });
}

LLVMValueRef FunctionLowering::lowerUnaryOperator (const cloth::Expression &source, const cloth::OperatorSelection &selection, LLVMValueRef evaluated,
                                                   bool check) {
	const LLVMValueRef self = memberReceiver(source, evaluated);
	if (!self) return nullptr;
	const auto &type = bf_body.expressions.at(&source).types.front();
	if (!type.classReference() && !valueReceiver(type))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "This operator requires a native value receiver",
		                           { { .span = source.getSpan(), .text = "unsupported operator receiver" } });
	checkMemberReceiver(self, type, bf_body.isDirectReceiver(source), check);
	return callMember(*selection.symbol, selection.instance, self, {});
}

LLVMValueRef FunctionLowering::lowerUnaryOperator (const cloth::Expression &operand, const cloth::ExpressionInfo &info) {
	if (info.dispatch && info.dispatch->kind != cloth::DispatchKind::Direct)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "This operator requires a native value receiver",
		                           { { .span = operand.getSpan(), .text = "unsupported operator receiver" } });
	return lowerUnaryOperator(operand, { .symbol = info.symbol, .instance = info.instance }, nullptr, info.receiverChecks.atAccess);
}

LLVMValueRef FunctionLowering::lowerSelectedBinary (const cloth::BinaryExpression &binary, const cloth::ExpressionInfo &info, LLVMValueRef left) {
	const auto unsupported = [&] {
		return cde::ClothDiagnostic(Code::UnsupportedLowering, "This operator selection has no native implementation",
		                            { { .span = binary.getSpan(), .text = "unsupported binary expression" } });
	};
	if (info.liftedEquality) {
		LLVMValueRef structReceiver = nullptr;
		const auto   evaluate       = [&] (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &context, LLVMValueRef value,
                                           bool check, bool receiver) -> OperatorOperand {
                        if (context)
                                return { .value = lowerUnaryOperator(source, *context, value, check),
					         .type  = mf_functions.signature(*context->symbol, context->instance).returns.front() };
                        const auto &type    = bf_body.expressions.at(&source).types.front();
                        const auto  payload = type.nullable() ? type.element() : type;
                        if (receiver && !value && mf_functions.program.structLayouts.contains(payload)) {
                                if (const auto place = structPlace(source)) {
                                        value = readValue(*place, type);
                                        const LLVMValueRef address =
                                                type.nullable() ?
					                        detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.get(payload), place->operand) :
					                        place->operand;
                                        structReceiver = packStructReceiver(address, place->owner);
                                }
                        }
                        return { .value = value ? value : lowerExpression(source), .type = type };
		};
		const auto                     lhs = evaluate(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments, !info.rightReceiver);
		const auto                     rhs = evaluate(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess, info.rightReceiver);
		const cloth::OperatorSelection selection{ .symbol = info.symbol, .instance = info.instance, .rightReceiver = info.rightReceiver };
		return sl_scalars.boolean(compareValues(lhs, rhs, binary.op.getOperator(), &selection, info.negateEquality, binary,
		                                        !info.leftContext && bf_body.isDirectReceiver(*binary.left),
		                                        !info.rightContext && bf_body.isDirectReceiver(*binary.right), structReceiver));
	}
	if (info.range || (info.dispatch && info.dispatch->kind != cloth::DispatchKind::Direct)) throw unsupported();
	const bool selected      = info.symbol && info.symbol->kind == cloth::SymbolKind::Operator;
	const bool rightReceiver = info.rightReceiver;
	const auto operand       = [&] (const cloth::Expression &source, const std::optional<cloth::OperatorSelection> &projection, LLVMValueRef evaluated,
                                  bool check, bool receiver) -> OperatorOperand {
                LLVMValueRef value = projection           ? lowerUnaryOperator(source, *projection, evaluated, check) :
		                           selected && receiver ? memberReceiver(source, evaluated) :
		                           evaluated            ? evaluated :
		                                                  lowerExpression(source);
                if (!value) return { .value = nullptr, .type = cloth::ResolvedType{} };
                cloth::ResolvedType type = projection ? mf_functions.signature(*projection->symbol, projection->instance).returns.front() :
		                                              bf_body.expressions.at(&source).types.front();
                if (selected && receiver) {
                        if (!type.classReference() && !valueReceiver(type)) throw unsupported();
                        if (projection && mf_functions.program.structLayouts.contains(type)) value = packStructReceiver(localSlot(type, value), {});
                        if (check) checkMemberReceiver(value, type, !projection && bf_body.isDirectReceiver(source), true);
                } else if (selected) {
                        const cloth::ResolvedType &parameter = mf_functions.signature(*info.symbol, info.instance).parameters.front();
                        value                                = snapshot(parameter, convertValue(value, type, parameter, source));
                        type                                 = parameter;
                }
                return { .value = value, .type = std::move(type) };
	};
	const OperatorOperand lhs = operand(*binary.left, info.leftContext, left, info.receiverChecks.beforeArguments, !rightReceiver);
	if (!lhs.value) return nullptr;
	const OperatorOperand rhs = operand(*binary.right, info.rightContext, nullptr, info.receiverChecks.atAccess, rightReceiver);
	if (!rhs.value) return nullptr;
	const cloth::Operator op = binary.op.getOperator();
	if (selected) {
		const OperatorOperand &self = rightReceiver ? rhs : lhs, &peer = rightReceiver ? lhs : rhs;
		if (!rightReceiver)
			checkMemberReceiver(self.value, self.type, !info.leftContext && bf_body.isDirectReceiver(*binary.left), info.receiverChecks.atAccess);
		if (info.receiverChecks.atAccess && cloth::isEquality(op) && (peer.type.nullable() ? peer.type.element() : peer.type).objectReference())
			validateReference(peer.value, peer.type, false);
		const LLVMValueRef result = callMember(*info.symbol, info.instance, self.value, { peer.value });
		return info.negateEquality ? sl_scalars.boolean(LLVMBuildIsNull(ir_builder, result, "")) : result;
	}
	if (info.types.empty()) throw unsupported();
	const cloth::ResolvedType &type = info.comparisonType ? *info.comparisonType : info.types.front();
	if (!sl_scalars.type(type) || (!cloth::isComparison(op) && !cloth::isNumericBinary(op))) throw unsupported();
	const LLVMValueRef a = convertValue(lhs.value, lhs.type, type, *binary.left), b = convertValue(rhs.value, rhs.type, type, *binary.right);
	return sl_scalars.binary(op, a, b, type);
}

LLVMValueRef FunctionLowering::compareValues (OperatorOperand left, OperatorOperand right, cloth::Operator op, const cloth::OperatorSelection *selection,
                                              bool negate, const cloth::Expression &at, bool directLeft, bool directRight, LLVMValueRef structReceiver) {
	const LLVMBasicBlockRef start  = LLVMGetInsertBlock(ir_builder);
	LLVMBasicBlockRef       done   = nullptr;
	LLVMValueRef            absent = nullptr;
	if (left.type.nullable() || right.type.nullable()) {
		const auto unpack = [&] (OperatorOperand &operand) {
			if (!operand.type.nullable()) return LLVMConstAllOnes(LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module)));
			const LLVMValueRef present = sl_scalars.predicate(detail::nullable::presence(ir_builder, operand.value));
			operand.value              = detail::nullable::payload(ir_builder, operand.value);
			operand.type               = operand.type.element();
			return present;
		};
		const LLVMValueRef a = unpack(left), b = unpack(right);
		absent                          = LLVMBuildICmp(ir_builder, op == cloth::ONotEqual ? LLVMIntNE : LLVMIntEQ, a, b, "");
		const LLVMBasicBlockRef present = appendBlock("equality.present");
		done                            = appendBlock("equality.end");
		LLVMBuildCondBr(ir_builder, LLVMBuildAnd(ir_builder, a, b, ""), present, done);
		LLVMPositionBuilderAtEnd(ir_builder, present);
	}
	const bool   reversed = selection && selection->rightReceiver;
	const auto  &receiver = reversed ? right : left, &peer = reversed ? left : right;
	const bool   direct = reversed ? directRight : directLeft;
	LLVMValueRef result = nullptr;
	if (selection) {
		LLVMValueRef self = receiver.value;
		if (mf_functions.program.structLayouts.contains(receiver.type))
			self = structReceiver ? structReceiver : packStructReceiver(localSlot(receiver.type, self), {});
		checkMemberReceiver(self, receiver.type, direct, true);
		if (peer.type.objectReference()) validateReference(peer.value, peer.type, false);
		const auto        &parameter = mf_functions.signature(*selection->symbol, selection->instance).parameters.front();
		const LLVMValueRef argument  = snapshot(parameter, convertValue(peer.value, peer.type, parameter, at));
		result                       = callMember(*selection->symbol, selection->instance, self, { argument });
	} else {
		objectData({ .handle = receiver.value, .directSelf = direct });
		objectData({ .handle = peer.value, .directSelf = directRight });
		result = mf_functions.dispatch.compare(ir_builder, receiver.type, op, receiver.value, peer.value, direct);
	}
	result = negate ? LLVMBuildIsNull(ir_builder, result, "") : sl_scalars.predicate(result);
	if (!done) return result;
	LLVMBasicBlockRef blocks[] = { start, LLVMGetInsertBlock(ir_builder) };
	LLVMValueRef      values[] = { absent, result };
	LLVMBuildBr(ir_builder, done);
	LLVMPositionBuilderAtEnd(ir_builder, done);
	const LLVMValueRef merged = LLVMBuildPhi(ir_builder, LLVMTypeOf(result), "");
	LLVMAddIncoming(merged, values, blocks, 2);
	return merged;
}

LLVMValueRef FunctionLowering::objectData (ObjectAccess access) const {
	const LLVMTypeRef byte = LLVMInt8TypeInContext(LLVMGetModuleContext(mf_functions.module));
	return detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::Data,
	                          { access.handle, LLVMConstInt(byte, access.directSelf, false) });
}

LLVMValueRef FunctionLowering::handleOrZero (LLVMValueRef value, const cloth::ResolvedType &type) const {
	if (!type.nullable()) return value;
	const LLVMValueRef payload = detail::nullable::payload(ir_builder, value);
	return LLVMBuildSelect(ir_builder, LLVMBuildIsNotNull(ir_builder, detail::nullable::presence(ir_builder, value), ""), payload,
	                       LLVMConstNull(LLVMTypeOf(payload)), "");
}

void FunctionLowering::validateReference (LLVMValueRef value, const cloth::ResolvedType &type, bool directSelf) const {
	if (type == cloth::ResolvedType(cloth::KNull)) return;
	const auto payload = type.nullable() ? type.element() : type;
	if (mf_functions.program.isNumber(payload)) {
		numberIs({ .handle = handleOrZero(value, type), .directSelf = directSelf }, payload);
		return;
	}
	if (!type.nullable()) {
		objectData({ .handle = value, .directSelf = directSelf });
		return;
	}
	const LLVMBasicBlockRef check = appendBlock("object.present"), done = appendBlock("object.checked");
	LLVMBuildCondBr(ir_builder, LLVMBuildIsNotNull(ir_builder, detail::nullable::presence(ir_builder, value), ""), check, done);
	LLVMPositionBuilderAtEnd(ir_builder, check);
	objectData({ .handle = detail::nullable::payload(ir_builder, value), .directSelf = directSelf });
	LLVMBuildBr(ir_builder, done);
	LLVMPositionBuilderAtEnd(ir_builder, done);
}

LLVMValueRef FunctionLowering::numberIs (const ObjectAccess &value, const cloth::ResolvedType &target) const {
	const LLVMTypeRef byte      = sl_scalars.type(cloth::ResolvedType(cloth::KBoolean));
	const bool        inlineInt = target == cloth::ResolvedType(cloth::KInteger) || mf_functions.program.isNumber(target);
	return detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::NumberIs,
	                          { value.handle, mf_functions.objects.typeTag(target), LLVMConstInt(byte, inlineInt, false),
	                            LLVMConstInt(byte, value.directSelf, false) });
}

LLVMValueRef FunctionLowering::equalNumbers (const ObjectAccess &left, const ObjectAccess &right) const {
	const LLVMTypeRef byte = sl_scalars.type(cloth::ResolvedType(cloth::KBoolean));
	return sl_scalars.predicate(
	        detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::NumberEqual,
	                           { left.handle, right.handle, LLVMConstInt(byte, left.directSelf, false), LLVMConstInt(byte, right.directSelf, false) }));
}

LLVMValueRef FunctionLowering::equalObjects (const ObjectAccess &left, const ObjectAccess &right, const bool nullable, const bool check) const {
	if (check) {
		LLVMBasicBlockRef done = nullptr;
		if (nullable) {
			const LLVMBasicBlockRef present = appendBlock("objects.present");
			done                            = appendBlock("objects.compared");
			const LLVMValueRef both =
			        LLVMBuildAnd(ir_builder, LLVMBuildIsNotNull(ir_builder, left.handle, ""), LLVMBuildIsNotNull(ir_builder, right.handle, ""), "");
			LLVMBuildCondBr(ir_builder, both, present, done);
			LLVMPositionBuilderAtEnd(ir_builder, present);
		}
		std::ignore = objectData(left);
		std::ignore = objectData(right);
		if (done) {
			LLVMBuildBr(ir_builder, done);
			LLVMPositionBuilderAtEnd(ir_builder, done);
		}
	}
	return LLVMBuildICmp(ir_builder, LLVMIntEQ, left.handle, right.handle, "");
}

void FunctionLowering::checkOwner (ObjectAccess owner) const {
	if (owner.permission) {
		if (!LLVMIsNull(owner.handle))
			detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::CheckBorrow, { owner.handle, owner.permission });
	} else if (owner.handle) {
		std::ignore = objectData(owner);
	}
}

void FunctionLowering::validateWrite (const ObjectAccess &owner) const {
	if (owner.permission || rc_write.atAccess) checkOwner(owner);
}

LoweredValue FunctionLowering::objectField (const cloth::Symbol &field, const ObjectAccess &access, const cloth::ResolvedType *receiver) const {
	const detail::ClassStorage &owner   = mf_functions.objects.declaringLayout(receiver ? *receiver : rt_self, field);
	const LLVMValueRef          storage = objectData(access);
	return { .operand = mf_functions.objects.fieldAddress(ir_builder, storage, owner, field),
		 .type    = mf_functions.objects.fieldType(owner, field),
		 .storage = ValueStorage::MutableSlot,
		 .owner   = access };
}

LoweredValue FunctionLowering::selfField (const cloth::Symbol &field) const {
	if (!lv_self) return objectField(field, { .handle = ir_self, .directSelf = true });
	checkOwner(lv_self->owner);
	const auto        &layout  = mf_functions.program.structLayouts.at(rt_self);
	const LLVMTypeRef  storage = mf_functions.valueTypes.get(rt_self);
	const unsigned     index   = LLVMElementAtOffset(LLVMGetModuleDataLayout(mf_functions.module), storage, layout.fieldOffsets.at(&field));
	const auto        &type    = layout.fields.at(index).type;
	LLVMValueRef       address = LLVMBuildStructGEP2(ir_builder, storage, lv_self->operand, index, "");
	const LLVMValueRef witness =
	        type.nullable() && type.element().array() ? mf_functions.valueTypes.arrayFieldWitness(ir_builder, rt_self, lv_self->operand, index) : nullptr;
	if (type.arrayExtent() && !rows::supported(type)) address = mf_functions.valueTypes.arrayData(ir_builder, type, address);
	return { .operand = address,
		 .type    = type,
		 .storage = ValueStorage::MutableSlot,
		 .place   = witness ? StoragePlace::Embedded : StoragePlace::Slot,
		 .witness = witness,
		 .owner   = lv_self->owner };
}

std::optional<LoweredValue> FunctionLowering::structPlace (const cloth::Expression &source) {
	const auto &info = bf_body.expressions.at(&source);
	const auto &view = info.types.front();
	// A presence proof can narrow the expression while the place still contains its tag.
	const auto borrow = [&] (LLVMValueRef address, bool nullable, const ObjectAccess &owner) -> LoweredValue {
		if (nullable && !view.nullable()) address = detail::nullable::payloadAddress(ir_builder, mf_functions.valueTypes.get(view), address);
		return { .operand = address, .type = view, .storage = ValueStorage::MutableSlot, .owner = owner };
	};
	if (const auto *local = namedLocal(source)) {
		if (local->storage == ValueStorage::MutableSlot) return borrow(local->operand, local->type.nullable(), local->owner);
	} else if (const auto *field = dynamic_cast<const cloth::FieldAccessExpression *>(&source); field && detail::isStoredField(info.symbol)) {
		if (const auto place = lowerField(*field, AddressUse::Borrow)) return borrow(place->operand, place->type.nullable(), place->owner);
	} else if (ir_self && dynamic_cast<const cloth::NameExpression *>(&source) && detail::isStoredField(info.symbol)) {
		const auto place = selfField(*info.symbol);
		return borrow(place.operand, place.type.nullable(), place.owner);
	} else if (const auto *index = dynamic_cast<const cloth::IndexExpression *>(&source); index && !info.indexed && isBuiltinOperation(info)) {
		ObjectAccess owner;
		if (const LLVMValueRef address = tryIndexAddress(*index, AddressUse::Borrow, &owner))
			return borrow(address, bf_body.expressions.at(index->array.get()).types.front().element().nullable(), owner);
	}
	return std::nullopt;
}

LLVMValueRef FunctionLowering::packStructReceiver (LLVMValueRef address, const ObjectAccess &owner) const {
	const LLVMContextRef context  = LLVMGetModuleContext(mf_functions.module);
	const LLVMValueRef   fields[] = { address, owner.handle ? owner.handle : LLVMConstNull(LLVMInt64TypeInContext(context)),
                                        owner.permission ? owner.permission : LLVMConstInt(LLVMInt8TypeInContext(context), owner.directSelf, false) };
	  return detail::packResults(ir_builder, fields);
}

LLVMValueRef FunctionLowering::memberReceiver (const cloth::Expression &source, LLVMValueRef evaluated) {
	const auto &info = bf_body.expressions.at(&source);
	if (info.types.empty() || !mf_functions.program.structLayouts.contains(info.types.front())) return evaluated ? evaluated : lowerExpression(source);
	if (!evaluated) {
		if (const auto place = structPlace(source)) return packStructReceiver(place->operand, place->owner);
		evaluated = lowerExpression(source);
	}
	return evaluated ? packStructReceiver(localSlot(info.types.front(), evaluated), {}) : nullptr;
}

bool FunctionLowering::valueReceiver (const cloth::ResolvedType &type) const {
	return type.primitiveFamily() || type.enumeration() || mf_functions.program.structLayouts.contains(type);
}

void FunctionLowering::checkMemberReceiver (LLVMValueRef self, const cloth::ResolvedType &type, bool directSelf, bool check) const {
	if (mf_functions.program.structLayouts.contains(type)) {
		checkOwner({ .handle = LLVMBuildExtractValue(ir_builder, self, 1, ""), .permission = LLVMBuildExtractValue(ir_builder, self, 2, "") });
	} else if (check && type.objectReference()) {
		objectData({ .handle = self, .directSelf = directSelf });
	}
}

void FunctionLowering::invokeConstructor (const cloth::ExpressionInfo &info, std::vector<LLVMValueRef> arguments, LLVMValueRef self) const {
	arguments.insert(arguments.begin(), self);
	const LLVMValueRef constructor = mf_functions.declareFunction(*info.symbol, info.instance);
	LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(constructor), constructor, arguments.data(), static_cast<unsigned>(arguments.size()), "");
}

LLVMValueRef FunctionLowering::lowerConstruction (const cloth::ClassCreationExpression &creation, const cloth::ExpressionInfo &info) {
	std::vector<LLVMValueRef> arguments = lowerArguments(creation.suppliedArguments, info);
	if (!info.fallsThrough) return nullptr;
	if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return afterTerminatingDefault(info);
	const cloth::ResolvedType &type = info.types.front();
	const LLVMValueRef         self = mf_functions.objects.create(ir_builder, type, mf_functions);
	invokeConstructor(info, std::move(arguments), self);
	return self;
}

LLVMValueRef FunctionLowering::lowerObjectCall (const cloth::CallSite &call, const cloth::ExpressionInfo &info, const cloth::Expression *receiver) {
	const bool numberState  = info.dispatch && info.dispatch->kind == cloth::DispatchKind::State && mf_functions.program.isNumber(info.dispatch->receiver);
	const LLVMValueRef self = numberState && receiver ? lowerAs(*receiver, info.dispatch->receiver) : receiver ? memberReceiver(*receiver) : ir_self;
	if (!self) return nullptr;
	const auto &type = receiver ? bf_body.expressions.at(receiver).types.front() : rt_self;
	if (!type.objectReference() && !valueReceiver(type))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Native member calls require a supported receiver type",
		                           { { .span = call.getSpan(), .text = "unsupported method dispatch" } });
	const bool directSelf = !receiver || bf_body.isDirectReceiver(*receiver);
	if (info.receiverChecks.beforeArguments) checkMemberReceiver(self, type, directSelf, true);
	std::vector<LLVMValueRef> arguments = lowerArguments(call.suppliedArguments, info, self);
	if (!info.fallsThrough) return nullptr;
	if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return afterTerminatingDefault(info);
	if (info.dispatch && info.dispatch->kind != cloth::DispatchKind::Direct) {
		const auto        &contract = *info.argumentContract;
		const auto        &typeArguments = mf_functions.arguments(info.contractInstance);
		const LLVMValueRef boxedMethod   = numberState ? mf_functions.declareMember(info.dispatch->contract, typeArguments) : nullptr;
		const LLVMValueRef function      = mf_functions.dispatch.method(ir_builder, *info.dispatch, typeArguments, self, directSelf, boxedMethod);
		arguments.insert(arguments.begin(), self);
		const LLVMTypeRef  signature = mf_functions.functionType(contract, info.contractInstance);
		const LLVMValueRef result    = LLVMBuildCall2(ir_builder, signature, function, arguments.data(), static_cast<unsigned>(arguments.size()), "");
		return adoptResults(result, mf_functions.signature(contract, info.contractInstance).returns);
	}
	checkMemberReceiver(self, type, directSelf, info.receiverChecks.atAccess);
	return callMember(*info.symbol, info.instance, self, std::move(arguments));
}

LLVMValueRef FunctionLowering::callMember (const cloth::Symbol &symbol, const cloth::GenericInstance *instance, LLVMValueRef self,
                                           std::vector<LLVMValueRef> arguments) {
	arguments.insert(arguments.begin(), self);
	const LLVMValueRef function = mf_functions.declareFunction(symbol, instance);
	const LLVMValueRef result =
	        LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(function), function, arguments.data(), static_cast<unsigned>(arguments.size()), "");
	return adoptResults(result, mf_functions.signature(symbol, instance).returns);
}

LLVMValueRef FunctionLowering::lowerCall (const cloth::CallExpression &call) {
	const cloth::ExpressionInfo &ei_call = bf_body.expressions.at(&call);
	if (ei_call.builtin && ei_call.builtin->operation == cloth::BuiltinOperation::Exit) return lowerExit(call, *ei_call.builtin);
	if (ei_call.callsLocal) {
		const LoweredValue &local      = m_locals.at(bf_body.references.at(&call.name));
		const auto          type       = local.type.nullable() ? local.type.element() : local.type;
		const auto          parameters = type.functionParameters(), results = type.functionResults();
		// Capture the current target before an argument can reassign this local.
		const LLVMValueRef        target = readValue(local, type);
		std::vector<LLVMValueRef> arguments;
		arguments.reserve(parameters.size());
		for (std::size_t i = 0; i < parameters.size(); ++i) {
			const LLVMValueRef arg = lowerArgument(*call.suppliedArguments[i].expression, parameters[i]);
			if (!arg) return nullptr;
			arguments.push_back(arg);
		}
		const LLVMTypeRef  signature = mf_functions.functionType(parameters, results, call.name.getSpan());
		const LLVMValueRef result    = LLVMBuildCall2(ir_builder, signature, target, arguments.data(), static_cast<unsigned>(arguments.size()), "");
		return adoptResults(result, results);
	}
	const cloth::Symbol *sym_callee = ei_call.symbol;
	if (sym_callee && sym_callee->kind == cloth::SymbolKind::Method) return lowerObjectCall(call, ei_call, nullptr);
	if (!sym_callee || sym_callee->kind != cloth::SymbolKind::Function || ei_call.dispatch) {
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a direct call to a free function",
		                           { { .span = call.getSpan(), .text = "unsupported call" } });
	}
	// Validate the callee's ABI before its arguments when evaluation can reach the call.
	const LLVMValueRef fn_callee = ei_call.fallsThrough && !hasTerminatingDefault(ei_call) ? mf_functions.declareFunction(*sym_callee, ei_call.instance) :
	                                                                                         nullptr;
	std::vector<LLVMValueRef> v_arguments = lowerArguments(call.suppliedArguments, ei_call);
	if (!ei_call.fallsThrough) return nullptr;
	if (!fn_callee) return afterTerminatingDefault(ei_call);
	const LLVMValueRef ir_result =
	        LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_callee), fn_callee, v_arguments.data(), static_cast<unsigned>(v_arguments.size()), "");
	return adoptResults(ir_result, mf_functions.signature(*sym_callee, ei_call.instance).returns);
}

bool FunctionLowering::hasTerminatingDefault (const cloth::ExpressionInfo &info) const {
	if (info.omittedParameters.empty()) return false;
	const auto &contract          = *std::get<const cloth::CallableSignature *>((info.argumentContract ? info.argumentContract : info.symbol)->declaration);
	const cloth::BodyFacts &facts = mf_functions.facts(info.contractInstance);
	return std::ranges::any_of(info.omittedParameters,
	                           [&] (std::size_t index) { return !facts.defaultEffects.at(&contract.parameters.at(index)).fallsThrough; });
}

LLVMValueRef FunctionLowering::afterTerminatingDefault (const cloth::ExpressionInfo &info) const {
	// The body checker types the enclosing expression with the call's declared results.
	// Its nominal continuation has no predecessors after a default that always exits.
	LLVMPositionBuilderAtEnd(ir_builder, appendBlock("default.unreachable"));
	if (info.types.empty()) return nullptr;
	const LLVMTypeRef ty_result = mf_functions.resultType(info.types);
	if (!ty_result) throw cde::ClothDiagnostic(Code::UnsupportedFunctionAbi, "LLVM lowering requires representable call results");
	return LLVMGetUndef(ty_result);
}

LLVMValueRef FunctionLowering::lowerArgument (const cloth::Expression &argument, const cloth::ResolvedType &type) {
	if (bf_body.expressions.at(&argument).fallsThrough && !mf_functions.valueTypes.localType(type))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported argument type",
		                           { { .span = argument.getSpan(), .text = "unsupported argument type" } });
	const LLVMValueRef value = lowerAs(argument, type);
	return value ? snapshot(type, value) : nullptr;
}

std::vector<LLVMValueRef> FunctionLowering::lowerArguments (const std::vector<cloth::CallArgument> &supplied, const cloth::ExpressionInfo &info,
                                                            LLVMValueRef self) {
	const cloth::Symbol          &contract  = *(info.argumentContract ? info.argumentContract : info.symbol);
	const cloth::DeclarationInfo &signature = mf_functions.signature(contract, info.contractInstance);
	std::vector<LLVMValueRef>     v_arguments(signature.parameters.size());
	// Evaluate in source order, then pass each value in its checked parameter position.
	for (std::size_t st_index = 0; st_index < supplied.size(); ++st_index) {
		const std::size_t          st_parameter = info.parameterForArgument.at(st_index);
		const cloth::ResolvedType &type         = signature.parameters.at(st_parameter);
		const cloth::Expression   &argument     = *supplied[st_index].expression;
		const LLVMValueRef         ir_argument  = lowerArgument(argument, type);
		if (!ir_argument) return v_arguments;
		v_arguments.at(st_parameter) = ir_argument;
	}
	const auto &cs_contract = *std::get<const cloth::CallableSignature *>(contract.declaration);
	for (const std::size_t st_index : info.omittedParameters) {
		const LLVMValueRef        fn_default = mf_functions.declareDefault(contract, st_index, info.contractInstance);
		std::vector<LLVMValueRef> prefix(v_arguments.begin(), v_arguments.begin() + static_cast<std::ptrdiff_t>(st_index));
		if (detail::hasObjectReceiver(contract, true)) prefix.insert(prefix.begin(), self);
		const LLVMValueRef ir_default =
		        LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_default), fn_default, prefix.data(), static_cast<unsigned>(prefix.size()), "");
		if (!mf_functions.facts(info.contractInstance).defaultEffects.at(&cs_contract.parameters.at(st_index)).fallsThrough) {
			LLVMBuildUnreachable(ir_builder);
			break;
		}
		v_arguments.at(st_index) = adoptResults(ir_default, ResultView(signature.parameters).subspan(st_index, 1));
	}
	return v_arguments;
}

LLVMValueRef FunctionLowering::formatExpression (const cloth::Expression &expression, const cloth::ProviderSelection &format) {
	if (format.formatter && !format.receiver.nullable() && !format.receiver.array()) {
		const LLVMValueRef self = memberReceiver(expression);
		if (!self) return nullptr;
		checkMemberReceiver(self, format.receiver, bf_body.isDirectReceiver(expression), true);
		return callMember(*format.formatter->symbol, format.formatterInstance, self, {});
	}
	const LLVMValueRef value = lowerExpression(expression);
	return value ? formatValue(format.receiver, value, format, expression) : nullptr;
}

LLVMValueRef FunctionLowering::formatValue (const cloth::ResolvedType &type, LLVMValueRef value, const cloth::ProviderSelection &format,
                                            const cloth::Expression &at) {
	const LLVMModuleRef module = mf_functions.module;
	const LLVMTypeRef   text   = detail::string_value::type(module);
	if (type.nullable()) {
		LLVMBasicBlockRef       absent  = LLVMGetInsertBlock(ir_builder);
		const LLVMBasicBlockRef present = appendBlock("format.present"), done = appendBlock("format.done");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(detail::nullable::presence(ir_builder, value)), present, done);
		LLVMPositionBuilderAtEnd(ir_builder, present);
		LLVMValueRef      formatted = formatValue(type.element(), detail::nullable::payload(ir_builder, value), format, at);
		LLVMBasicBlockRef end       = LLVMGetInsertBlock(ir_builder);
		LLVMBuildBr(ir_builder, done);
		LLVMPositionBuilderAtEnd(ir_builder, done);
		LLVMValueRef result = LLVMBuildPhi(ir_builder, text, "");
		LLVMValueRef nil    = detail::string_value::constant(module, cloth::toString(cloth::KNull));
		LLVMAddIncoming(result, &nil, &absent, 1);
		LLVMAddIncoming(result, &formatted, &end, 1);
		return result;
	}
	if (type.array()) {
		const LLVMTypeRef   word  = sl_scalars.type(cloth::ResolvedType(cloth::KUsize));
		const auto          extent = type.arrayExtent();
		const auto          cells  = extent && !rows::supported(type) ?
		                                     growable::Elements{ .data = storeInEntrySlot(value), .length = LLVMConstInt(word, *extent, false) } :
		                                     growable::elements(ir_builder, snapshot(type, value));
		cloth::ResolvedType strings(cloth::KString);
		strings.suffixes.emplace_back(cloth::semantic::arraySuffix());
		const LLVMValueRef slot   = allocateArrayOwner(strings, ArrayLifetimes::Kind::Temporary);
		const auto         cell   = mf_functions.valueTypes.cellLayout(strings.element());
		const auto         append = [&] (LLVMValueRef part) { growable::append(ir_builder, module, slot, storeInEntrySlot(part), cell); };
		append(detail::string_value::constant(module, cloth::toString(cloth::OBracketOpen)));
		LLVMBasicBlockRef       start = LLVMGetInsertBlock(ir_builder);
		const LLVMBasicBlockRef test = appendBlock("format.index"), body = appendBlock("format.element"), done = appendBlock("format.end");
		LLVMBuildBr(ir_builder, test);
		LLVMPositionBuilderAtEnd(ir_builder, test);
		const LLVMValueRef index = LLVMBuildPhi(ir_builder, word, "");
		LLVMValueRef       zero  = LLVMConstNull(word);
		LLVMAddIncoming(index, &zero, &start, 1);
		LLVMBuildCondBr(ir_builder, LLVMBuildICmp(ir_builder, LLVMIntULT, index, cells.length, ""), body, done);
		LLVMPositionBuilderAtEnd(ir_builder, body);
		const auto         scope     = al_arrays.mark();
		const LLVMValueRef separator = detail::string_value::constant(module, std::string(cloth::toString(cloth::OComma)) + " ");
		append(LLVMBuildSelect(ir_builder, LLVMBuildIsNull(ir_builder, index, ""), LLVMConstNull(text), separator, ""));
		const auto         elementType = rows::supported(type) ? rows::openType(type.element()) : type.element();
		const LLVMTypeRef  element     = mf_functions.valueTypes.localType(elementType);
		LLVMValueRef       offset  = index;
		const LLVMValueRef address = LLVMBuildGEP2(ir_builder, element, cells.data, &offset, 1, "");
		append(formatValue(elementType, LLVMBuildLoad2(ir_builder, element, address, ""), format, at));
		al_arrays.endScope(scope);
		LLVMValueRef      next = LLVMBuildAdd(ir_builder, index, LLVMConstInt(word, 1, false), "");
		LLVMBasicBlockRef end  = LLVMGetInsertBlock(ir_builder);
		LLVMAddIncoming(index, &next, &end, 1);
		LLVMBuildBr(ir_builder, test);
		LLVMPositionBuilderAtEnd(ir_builder, done);
		append(detail::string_value::constant(module, cloth::toString(cloth::OBracketClose)));
		const auto         parts  = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, mf_functions.valueTypes.localType(strings), slot, ""));
		const LLVMValueRef result = storeInEntrySlot(LLVMConstNull(text));
		bl_builtins.call("cloth_rt_text_join", LLVMVoidTypeInContext(LLVMGetModuleContext(module)), { result, parts.data, parts.length });
		return LLVMBuildLoad2(ir_builder, text, result, "");
	}
	if (format.formatter) {
		const LLVMValueRef self = mf_functions.program.structLayouts.contains(type) ? packStructReceiver(localSlot(type, value), {}) : value;
		checkMemberReceiver(self, type, false, true);
		return callMember(*format.formatter->symbol, format.formatterInstance, self, {});
	}
	if (type.objectReference()) return mf_functions.dispatch.format(ir_builder, type, value, bf_body.isDirectReceiver(at), format.callsFormatter);
	if (type == cloth::ResolvedType(cloth::KTypeinfo)) return LLVMBuildLoad2(ir_builder, text, value, "");
	if (type.enumeration()) return bl_builtins.enumName(type, value);
	if (type == cloth::ResolvedType(cloth::KNull)) return detail::string_value::constant(module, cloth::toString(cloth::KNull));
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Missing checked text formatter", { { .span = at.getSpan(), .text = type.spelling() } });
}

LLVMValueRef FunctionLowering::lowerProvider (const cloth::ProviderAccessExpression &expr, const cloth::ExpressionInfo &info,
                                              const cloth::ProviderSelection &provider) {
	using Kind  = cloth::ProviderKind;
	using Query = cloth::MetadataQuery;
	auto &types = mf_functions.valueTypes;
	if (provider.kind == Kind::Format) return formatExpression(*expr.receiver, provider);
	const LLVMValueRef value = provider.typeReceiver ? nullptr : lowerExpression(*expr.receiver);
	if (!provider.typeReceiver && !value) return nullptr;
	const auto &result = info.types.front();
	if (!std::holds_alternative<std::monostate>(info.numericConstant)) return detail::scalarConstant(sl_scalars.type(result), info.numericConstant);
	switch (provider.kind) {
	case Kind::Type:
		return types.metadata(provider.receiver);
	case Kind::StringSize:
		return detail::string_value::scalarCount(ir_builder, value);
	case Kind::ArraySize:
		return growable::elements(ir_builder, value).length;
	case Kind::StorageSize:
		if (const auto layout = mf_functions.program.storageLayout(provider.receiver))
			return LLVMConstInt(sl_scalars.type(result), layout->size, false);
		break;
	case Kind::EnumName:
		return bl_builtins.enumName(provider.receiver, value);
	case Kind::EnumValues: {
		std::vector<LLVMValueRef> tags;
		const LLVMTypeRef         tag   = sl_scalars.type(provider.receiver);
		const auto                count = cloth::semantic::enumeration(provider.receiver)->cases.size();
		tags.reserve(count);
		for (std::size_t i = 0; i < count; ++i) tags.push_back(LLVMConstInt(tag, i, false));
		return LLVMConstArray2(tag, tags.data(), tags.size());
	}
	case Kind::Metadata: {
		const LLVMTypeRef record = types.metadataType();
		const auto        field  = [&] (unsigned index) {
                        return LLVMBuildLoad2(ir_builder, LLVMStructGetTypeAtIndex(record, index), LLVMBuildStructGEP2(ir_builder, record, value, index, ""),
			                              "");
		};
		if (!provider.metadata) break;
		const auto query = *provider.metadata;
		if (!bf_body.expressions.at(expr.receiver.get()).representedType) {
			if (query == Query::Element) bl_builtins.guard(LLVMBuildIsNull(ir_builder, field(5), ""), "type metadata requires an array");
			if (query == Query::Extent) bl_builtins.guard(LLVMBuildIsNull(ir_builder, field(6), ""), "type metadata requires a fixed extent");
			if (query == Query::Width) bl_builtins.guard(LLVMBuildIsNull(ir_builder, field(8), ""), "type metadata requires a numeric type");
		}
		switch (query) {
		case Query::Element:
			return field(1);
		case Query::Rank:
			return field(2);
		case Query::Extent:
			return field(3);
		case Query::Width:
			return field(4);
		case Query::IsArray:
			return field(5);
		case Query::HasExtent:
			return field(6);
		case Query::IsUnsigned:
			return field(7);
		case Query::IsNumeric:
			return field(8);
		}
		break;
	}
	default:
		break;
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Missing native implementation for a checked data provider",
	                           { { .span = expr.getSpan(), .text = "data provider used here" } });
}

LLVMValueRef FunctionLowering::lowerExit (const cloth::CallExpression &call, const cloth::BuiltinCall &builtin) {
	LLVMValueRef ir_status = lowerAs(*call.suppliedArguments.front().expression, builtin.parameters.front());
	if (!ir_status) return nullptr;
	if (call.suppliedArguments.size() > 1) {
		const LLVMValueRef ir_message = lowerAs(*call.suppliedArguments[1].expression, builtin.parameters[1]);
		if (!ir_message) return nullptr;
		const detail::string_value::Bytes by_text       = detail::string_value::bytes(ir_builder, ir_message);
		LLVMValueRef                      v_arguments[] = { ir_status, by_text.data, by_text.length };
		const LLVMValueRef                fn_exit       = detail::declareExitMessage(mf_functions.module);
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_exit), fn_exit, v_arguments, 3, "");
	} else {
		const LLVMValueRef fn_exit = detail::declareExit(mf_functions.module);
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(fn_exit), fn_exit, &ir_status, 1, "");
	}
	LLVMBuildUnreachable(ir_builder);
	return nullptr;
}

LLVMValueRef FunctionLowering::storeInEntrySlot (LLVMValueRef value) const {
	const LLVMValueRef ir_slot = detail::allocateEntrySlot(ir_builder, LLVMTypeOf(value));
	LLVMBuildStore(ir_builder, value, ir_slot);
	return ir_slot;
}

const LoweredValue &FunctionLowering::bindLocal (const cloth::Token &name, const cloth::ResolvedType &type, LLVMValueRef value, bool isMutable) {
	const ValueStorage vs_storage = isMutable                                                                           ? ValueStorage::MutableSlot :
	                                (cloth::semantic::hasArrayShape(type) || mf_functions.valueTypes.ownsBuffers(type)) ? ValueStorage::ReadOnlySlot :
	                                                                                                                      ValueStorage::Direct;
	if (vs_storage != ValueStorage::Direct) value = localSlot(type, value, ArrayLifetimes::Kind::Local);
	// A deferred block can bind the same declaration at several read sites.
	m_locals.erase(&name);
	return m_locals.emplace(&name, LoweredValue{ .operand = value, .type = type, .storage = vs_storage }).first->second;
}

void FunctionLowering::lowerBinding (const cloth::BindingDeclaration &binding) {
	if (bf_body.deferredBindings.contains(&binding.name)) return;
	if (!bf_body.controlFlow.at(&binding).fallsThrough) {
		// An inferred local has no type when the initializer leaves before producing a value.
		lowerExpression(*binding.initializer);
		return;
	}
	const auto it_type = bf_body.localTypes.find(&binding.name);
	if (it_type == bf_body.localTypes.end() || !mf_functions.valueTypes.localType(it_type->second)) {
		throw cde::ClothDiagnostic(
		        Code::UnsupportedLowering, "LLVM lowering requires a supported storage type for this local",
		        { { .span = binding.type ? binding.type->getSpan() : binding.initializer->getSpan(), .text = "unsupported local type" } });
	}
	if (const LLVMValueRef ir_value = lowerAs(*binding.initializer, it_type->second)) {
		guardBindingConstraint(binding.name, ir_value);
		bindLocal(binding.name, it_type->second, ir_value, binding.isMutable);
	}
}

void FunctionLowering::guardBindingConstraint (const cloth::Token &write, LLVMValueRef value) {
	const auto it_check = bf_body.constraintChecks.find(&write);
	if (it_check == bf_body.constraintChecks.end()) return;
	const cloth::BindingConstraint &constraint = bf_body.bindingConstraints.at(it_check->second);
	const cloth::ResolvedType      &type       = bf_body.localTypes.at(it_check->second);
	const LLVMTypeRef               ty_value   = LLVMTypeOf(value);
	const RangeValue                range{ .start     = detail::scalarConstant(ty_value, constraint.lower),
		                               .end       = detail::scalarConstant(ty_value, constraint.upper),
		                               .inclusive = bl_builtins.number(1, constraint.upperInclusive) };
	bl_builtins.guard(LLVMBuildNot(ir_builder, rangeContains(range, value, type), ""), "binding constraint violated");
}

LoweredValue FunctionLowering::mutableTarget (const cloth::Statement &write, const cloth::Token &name) const {
	const auto          it_target = bf_body.references.find(&name);
	const LoweredValue *lv_target = it_target == bf_body.references.end() ? nullptr : findLocal(it_target->second);
	if (!lv_target && ir_self && it_target != bf_body.references.end() && !bf_body.writes.contains(&write)) {
		if (const auto *field = mf_functions.field(it_target->second)) return selfField(*field);
	}
	if (!lv_target || lv_target->storage != ValueStorage::MutableSlot || bf_body.writes.contains(&write)) {
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a built-in update on a mutable local",
		                           { { .span = name.getSpan(), .text = "unsupported assignment target" } });
	}
	return *lv_target;
}

void FunctionLowering::lowerAssignment (const cloth::AssignmentStatement &assignment) {
	// The checker records a compound assignment's read and arithmetic on its synthetic binary expression.
	storeExpression(mutableTarget(assignment, assignment.name), *assignment.value, &assignment.name);
}

void FunctionLowering::lowerElementAssignment (const cloth::IndexExpression &target, cloth::Operator op, const cloth::Expression *value,
                                               const cloth::BinaryExpression *compound) {
	const cloth::ExpressionInfo &ei_array = bf_body.expressions.at(target.array.get());
	if (!ei_array.fallsThrough) {
		lowerExpression(*target.array);
		return;
	}
	const cloth::ResolvedType &rt_array = ei_array.types.front();
	if (lowerRectangularWrite(target, op, value, compound)) return;
	if (growable::supported(rt_array)) {
		const auto lv_array = writableArray(*target.array);
		if (!lv_array || lv_array->storage != ValueStorage::MutableSlot)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a writable growable array local",
			                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
		return lowerGrowableElementAssignment(*lv_array, target, op, value, compound);
	}
	ObjectAccess       owner;
	ReloadPointer      reload;
	const LLVMValueRef ir_buffer = rt_array.array() ? tryArrayAddress(*target.array, AddressUse::Write, &owner, &reload) : nullptr;
	if (!ir_buffer)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a mutable fixed-size array for this assignment",
		                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
	const LLVMTypeRef  ty_array  = mf_functions.valueTypes.slotType(rt_array);
	const LLVMValueRef ir_offset = lowerArrayOffset(*target.index, ty_array);
	if (!ir_offset) return;
	checkOwner(owner);
	const LLVMValueRef        ir_address = arrayElementAddress(ty_array, reload ? reload() : ir_buffer, ir_offset);
	const cloth::ResolvedType rt_element = rt_array.element();
	LoweredValue              lv_element{
		.operand = ir_address, .type = rt_element, .storage = ValueStorage::MutableSlot, .place = detail::arrayElementPlace(rt_element), .owner = owner
	};
	if (reload)
		lv_element.reload = [this, ty_array, reload, ir_offset] {
			return SlotAddress{ .operand = arrayElementAddress(ty_array, reload(), ir_offset) };
		};
	if (compound) return storeCompound(lv_element, *compound);
	if (value) return storeExpression(lv_element, *value);
	lowerUpdate(lv_element, target, op);
}

LLVMValueRef FunctionLowering::rowAddress (const LoweredValue &root, std::span<const LLVMValueRef> offsets) {
	checkOwner(root.owner);
	auto         type  = rows::openType(root.type.nullable() ? root.type.element() : root.type);
	auto        &types = mf_functions.valueTypes;
	LLVMValueRef slot  = root.address().operand;
	if (root.type.nullable()) slot = detail::nullable::payloadAddress(ir_builder, types.localType(type), slot);
	for (LLVMValueRef offset : offsets) {
		const auto cells = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot, ""));
		sl_scalars.checkedArrayIndex(offset, true, cells.length);
		type = type.element();
		slot = LLVMBuildGEP2(ir_builder, types.localType(type), cells.data, &offset, 1, "");
	}
	return slot;
}

LLVMValueRef FunctionLowering::rowOffsets (const LoweredValue &root, const std::vector<const cloth::IndexExpression *> &path,
                                           std::vector<LLVMValueRef> &offsets) {
	auto         type  = rows::openType(root.type.nullable() ? root.type.element() : root.type);
	auto        &types = mf_functions.valueTypes;
	LLVMValueRef slot  = nullptr;
	for (const auto *index : std::views::reverse(path)) {
		const LLVMValueRef raw = lowerExpression(*index->index);
		if (!raw) return nullptr;
		if (!slot || arrayReadSlot(*index->index) == AddressUse::ReadOnly) slot = rowAddress(root, offsets);
		const auto   cells     = growable::elements(ir_builder, LLVMBuildLoad2(ir_builder, types.localType(type), slot, ""));
		const auto  &indexType = bf_body.expressions.at(index->index.get()).types.front();
		LLVMValueRef offset    = sl_scalars.checkedArrayIndex(raw, indexType.unsignedInteger(), cells.length);
		offsets.push_back(offset);
		type = type.element();
		slot = LLVMBuildGEP2(ir_builder, types.localType(type), cells.data, &offset, 1, "");
	}
	return slot;
}

bool FunctionLowering::lowerRectangularWrite (const cloth::IndexExpression &target, cloth::Operator op, const cloth::Expression *value,
                                              const cloth::BinaryExpression *compound) {
	std::vector<const cloth::IndexExpression *> path;
	const auto                                 &base = indexRoot(target, path);
	if (path.empty()) return false;
	const auto &baseType = bf_body.expressions.at(&base).types.front();
	if (!rows::supported(baseType)) return false;
	const auto root = writableArray(base);
	if (!root || root->storage != ValueStorage::MutableSlot)
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a writable rectangular array",
		                           { { .span = target.getSpan(), .text = "unsupported array assignment target" } });
	std::vector<LLVMValueRef> offsets;
	const LLVMValueRef        cell = rowOffsets(*root, path, offsets);
	if (!cell) return true;
	const auto type = rows::openType(bf_body.expressions.at(target.array.get()).types.front().element());
	// The RHS may replace the whole array. Retain coordinates and resolve them again before writing.
	LLVMValueRef result = nullptr;
	if (compound) {
		const LLVMValueRef old = readValue({ .operand = cell, .type = type, .storage = ValueStorage::ReadOnlySlot },
		                                   bf_body.expressions.at(compound->left.get()).types.front());
		result                 = lowerBinary(*compound, old);
		if (result) result = convertValue(result, bf_body.expressions.at(compound).types.front(), type, *compound);
	} else if (value) {
		result = lowerAs(*value, type);
	} else {
		lowerUpdate({ .operand = cell, .type = type, .storage = ValueStorage::MutableSlot }, target, op);
		return true;
	}
	if (!result) return true;
	if (type.array()) {
		const LLVMValueRef offset = offsets.back();
		offsets.pop_back();
		auto parent = type;
		parent.suffixes.push_back(cloth::semantic::arraySuffix());
		const auto layout = rows::layout(mf_functions.module, mf_functions.program, parent);
		rows::call(ir_builder, mf_functions.module, "cloth_rt_rows_set",
		           { rowAddress(*root, offsets), offset, storeInEntrySlot(result), layout.rank, layout.stride, layout.alignment });
		if (root->witness) {
			const SlotAddress field = root->address();
			mf_functions.valueTypes.updateGrowableWitness(ir_builder, root->type, field.operand, field.witness);
		}
	} else {
		LLVMBuildStore(ir_builder, result, rowAddress(*root, offsets));
	}
	return true;
}

void FunctionLowering::lowerGrowableElementAssignment (const LoweredValue &array, const cloth::IndexExpression &target, cloth::Operator op,
                                                       const cloth::Expression *value, const cloth::BinaryExpression *compound) {
	const cloth::ResolvedType rt_array = array.type.nullable() ? array.type.element() : array.type;
	const LLVMValueRef        ir_index = lowerExpression(*target.index);
	if (!ir_index) return;
	checkOwner(array.owner);
	const cloth::ResolvedType &rt_index   = bf_body.expressions.at(target.index.get()).types.front();
	const cloth::ResolvedType  rt_element = rt_array.element();
	const LLVMTypeRef          ty_element = mf_functions.valueTypes.slotType(rt_element);
	const growable::Elements   before     = growable::elements(ir_builder, readValue(array, rt_array));
	LLVMValueRef               ir_offset  = sl_scalars.checkedArrayIndex(ir_index, rt_index.unsignedInteger(), before.length);
	const auto cellAt = [&] (const growable::Elements &elements) { return LLVMBuildGEP2(ir_builder, ty_element, elements.data, &ir_offset, 1, ""); };
	if (!compound && !value) {
		lowerUpdate({ .operand = cellAt(before), .type = rt_element, .storage = ValueStorage::MutableSlot }, target, op);
		return;
	}
	LLVMValueRef ir_new = nullptr;
	if (compound) {
		const LLVMValueRef ir_old = readValue({ .operand = cellAt(before), .type = rt_element, .storage = ValueStorage::ReadOnlySlot },
		                                      bf_body.expressions.at(compound->left.get()).types.front());
		ir_new                    = lowerBinary(*compound, ir_old);
		if (ir_new) ir_new = convertValue(ir_new, bf_body.expressions.at(compound).types.front(), rt_element, *compound);
	} else {
		ir_new = lowerAs(*value, rt_element);
	}
	if (!ir_new) return;
	checkOwner(array.owner);
	// The RHS can replace or reallocate the buffer. Keep the coordinate, then check it against the new length.
	const growable::Elements after = growable::elements(ir_builder, readValue(array, rt_array));
	sl_scalars.checkedArrayIndex(ir_offset, true, after.length);
	mf_functions.valueTypes.storeLocal(ir_builder, rt_element, cellAt(after), ir_new);
}

void FunctionLowering::lowerSelectedUpdate (const cloth::Expression &target, LLVMValueRef receiver, const cloth::Expression *right,
                                            const cloth::ExpressionInfo &info) {
	if (!receiver) return;
	const auto &type   = bf_body.expressions.at(&target).types.front();
	const bool  direct = bf_body.isDirectReceiver(target);
	if (rc_write.beforeArguments) checkMemberReceiver(receiver, type, direct, true);
	std::vector<LLVMValueRef> args;
	if (right) {
		const auto        &parameter = mf_functions.signature(*info.symbol, info.instance).parameters.front();
		const LLVMValueRef value     = lowerAs(*right, parameter);
		if (!value) return;
		args.push_back(snapshot(parameter, value));
	}
	checkMemberReceiver(receiver, type, direct, true);
	callMember(*info.symbol, info.instance, receiver, std::move(args));
}

LLVMValueRef FunctionLowering::lowerIndexed (const cloth::IndexExpression &index, const cloth::IndexedAccess &access, const cloth::ExpressionInfo &info,
                                             const cloth::Token *writeOp, const cloth::Expression *right, const cloth::BinaryExpression *compound) {
	const auto        &signature = mf_functions.signature(*access.operation, access.operationInstance);
	const LLVMValueRef receiver  = memberReceiver(*index.array);
	if (!receiver) return nullptr;
	const auto &type   = bf_body.expressions.at(index.array.get()).types.front();
	const bool  direct = bf_body.isDirectReceiver(*index.array);
	const auto  check  = [&] { checkMemberReceiver(receiver, type, direct, true); };
	check();
	LLVMValueRef subscript = lowerAs(*index.index, signature.parameters.front());
	if (!subscript) return nullptr;
	subscript           = snapshot(signature.parameters.front(), subscript);
	const auto validate = [&] {
		check();
		if (access.validator) {
			sl_scalars.requireValidIndex(callMember(*access.validator, access.validatorInstance, receiver, { subscript }));
			check();
		}
	};
	validate();
	if (!writeOp) return callMember(*access.operation, access.operationInstance, receiver, { subscript });
	const auto   op          = writeOp->getOperator();
	const auto  &destination = signature.parameters.at(1);
	LLVMValueRef value       = nullptr;
	if (op == cloth::OAssign) {
		value = lowerAs(*right, destination);
	} else {
		const auto  &getter  = bf_body.expressions.at(&index);
		LLVMValueRef old     = callMember(*getter.symbol, getter.instance, receiver, { subscript });
		const auto  &element = getter.types.front();
		if (info.symbol != access.operation) {
			if (element.classReference()) {
				lowerSelectedUpdate(index, old, right, info);
				return nullptr;
			}
			const LLVMValueRef storage = mf_functions.program.structLayouts.contains(element) ? localSlot(element, old) : nullptr;
			lowerSelectedUpdate(index, storage ? packStructReceiver(storage, {}) : old, right, info);
			if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return nullptr;
			value = convertValue(storage ? mf_functions.valueTypes.loadLocal(ir_builder, element, storage) : old, element, destination, index);
		} else if (compound) {
			value = lowerBinary(*compound, old);
			if (value) value = convertValue(value, bf_body.expressions.at(compound).types.front(), destination, *compound);
		} else {
			const LLVMTypeRef  stored = LLVMTypeOf(old);
			const LLVMValueRef one    = element.floating() ? LLVMConstReal(stored, 1) : LLVMConstInt(stored, 1, false);
			value = convertValue(sl_scalars.binary(op == cloth::OPlusPlus ? cloth::OPlus : cloth::OMinus, old, one, element), element, destination,
			                     index);
		}
	}
	if (!value) return nullptr;
	value = snapshot(destination, value);
	validate();
	return callMember(*access.operation, access.operationInstance, receiver, { subscript, value });
}

void FunctionLowering::lowerFieldWrite (const cloth::FieldWriteStatement &write) {
	if (!bf_body.writes.contains(&write)) {
		if (const auto *ie_index = dynamic_cast<const cloth::IndexExpression *>(write.target.get()))
			return lowerElementAssignment(*ie_index, write.op.getOperator(), write.value.get(), write.compound.get());
		if (const auto *fa_field = dynamic_cast<const cloth::FieldAccessExpression *>(write.target.get())) {
			if (!bf_body.expressions.at(fa_field->receiver.get()).fallsThrough) {
				lowerExpression(*fa_field->receiver);
				return;
			}
			if (const std::optional<LoweredValue> opt_field = lowerField(*fa_field, AddressUse::Write)) {
				if (write.compound) return storeCompound(*opt_field, *write.compound);
				if (write.value) return storeExpression(*opt_field, *write.value);
				return lowerUpdate(*opt_field, *write.target, write.op.getOperator());
			}
		}
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a built-in write to a mutable local struct field",
	                           { { .span = write.target->getSpan(), .text = "unsupported field assignment target" } });
}

void FunctionLowering::storeExpression (const LoweredValue &target, const cloth::Expression &value, const cloth::Token *write) {
	if (const LLVMValueRef ir_value = lowerAs(value, target.type)) {
		validateWrite(target.owner);
		if (write) guardBindingConstraint(*write, ir_value);
		const SlotAddress address = target.address();
		if (growable::ownsBuffer(target.type))
			assignArray(address.operand, target.type, ir_value, address.witness);
		else
			mf_functions.valueTypes.storeLocal(ir_builder, target.type, address.operand, ir_value, target.place, address.witness);
	}
}

void FunctionLowering::storeCompound (const LoweredValue &target, const cloth::BinaryExpression &compound) {
	// Capture the element or field before the right operand can change the target.
	const cloth::ExpressionFacts &ef_facts = bf_body.expressions;
	const LLVMValueRef            ir_old   = readValue(target, ef_facts.at(compound.left.get()).types.front());
	if (const LLVMValueRef ir_new = lowerBinary(compound, ir_old)) {
		validateWrite(target.owner);
		const SlotAddress address = target.address();
		mf_functions.valueTypes.storeLocal(ir_builder, target.type, address.operand,
		                                   convertValue(ir_new, ef_facts.at(&compound).types.front(), target.type, compound), target.place,
		                                   address.witness);
	}
}

void FunctionLowering::lowerUpdate (const LoweredValue &target, const cloth::Expression &read, cloth::Operator op, const cloth::Token *write) {
	const cloth::ResolvedType &rt_read  = bf_body.expressions.at(&read).types.front();
	const LLVMValueRef         ir_old   = readValue(target, rt_read);
	const LLVMTypeRef          ty_value = LLVMTypeOf(ir_old);
	const LLVMValueRef         ir_one   = rt_read.floating() ? LLVMConstReal(ty_value, 1.) : LLVMConstInt(ty_value, 1, false);
	const cloth::Operator      o_op     = op == cloth::OPlusPlus ? cloth::OPlus : cloth::OMinus;
	const LLVMValueRef         ir_new   = sl_scalars.binary(o_op, ir_old, ir_one, rt_read);
	const LLVMValueRef         ir_value = convertValue(ir_new, rt_read, target.type, read);
	if (write) guardBindingConstraint(*write, ir_value);
	mf_functions.valueTypes.storeLocal(ir_builder, target.type, target.operand, ir_value, target.place, target.witness);
}

LLVMValueRef FunctionLowering::localSlot (const cloth::ResolvedType &type, LLVMValueRef value, ArrayLifetimes::Kind kind) {
	auto &types = mf_functions.valueTypes;
	if (growable::ownsBuffer(type)) return ownArray(type, value, kind);
	if (!types.ownsBuffers(type)) return types.allocateLocal(ir_builder, type, value);
	const LLVMTypeRef  stored = types.slotType(type);
	const LLVMValueRef slot   = al_arrays.own(stored, kind, false, types.bufferDisposer(type, StoragePlace::Slot));
	types.initializeSlot(ir_builder, type, slot, value);
	return slot;
}

LLVMValueRef FunctionLowering::snapshot (const cloth::ResolvedType &type, LLVMValueRef value) {
	if (!mf_functions.valueTypes.ownsBuffers(type)) return value;
	const LLVMValueRef ir_slot = ownArray(type, value, ArrayLifetimes::Kind::Temporary);
	return LLVMBuildLoad2(ir_builder, LLVMTypeOf(value), ir_slot, "");
}

LLVMValueRef FunctionLowering::adoptResults (LLVMValueRef value, ResultView types) {
	// The callee transferred each result buffer. Register it even when the caller discards the result.
	for (std::size_t st_slot = 0; st_slot < types.size(); ++st_slot) {
		if (!mf_functions.valueTypes.ownsBuffers(types[st_slot])) continue;
		const LLVMValueRef ir_buffer = detail::selectResult(ir_builder, value, types.size(), st_slot);
		const LLVMValueRef ir_owner  = allocateArrayOwner(types[st_slot], ArrayLifetimes::Kind::Temporary);
		LLVMBuildStore(ir_builder, ir_buffer, ir_owner);
	}
	return value;
}

std::vector<LLVMValueRef> FunctionLowering::lowerValues (const cloth::Expression &expression, ResultView destinations) {
	const cloth::ExpressionInfo &info      = bf_body.expressions.at(&expression);
	if (destinations.size() == 1 && info.resultKind() == cloth::ResultKind::Single) return { lowerAs(expression, destinations.front()) };
	const LLVMValueRef           ir_result = lowerExpression(expression);
	std::vector<LLVMValueRef>    v_results;
	if (!info.fallsThrough) return v_results;
	v_results.reserve(destinations.size());
	for (std::size_t st_index = 0; st_index < destinations.size(); ++st_index) {
		const std::size_t  st_source = info.types.size() == 1 ? 0 : st_index;
		const LLVMValueRef ir_slot   = detail::selectResult(ir_builder, ir_result, info.types.size(), st_source);
		v_results.push_back(convertValue(ir_slot, info.types.at(st_source), destinations[st_index], resultSource(expression, st_source)));
	}
	return v_results;
}

ResultExit FunctionLowering::makeResultExit (ResultView types, LLVMBasicBlockRef block) {
	ResultExit exit{ .types = types, .block = block, .phi = nullptr, .buffers = {}, .scope = {} };
	if (!types.empty()) {
		const LLVMTypeRef ty_result = mf_functions.resultType(types);
		if (!ty_result) throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires representable result types");
		exit.buffers.reserve(types.size());
		for (const cloth::ResolvedType &type : types) {
			exit.buffers.push_back(mf_functions.valueTypes.ownsBuffers(type) ? allocateArrayOwner(type, ArrayLifetimes::Kind::Temporary) : nullptr);
		}
		const LLVMBasicBlockRef bb_site = LLVMGetInsertBlock(ir_builder);
		LLVMPositionBuilderAtEnd(ir_builder, block);
		exit.phi = LLVMBuildPhi(ir_builder, ty_result, "");
		LLVMPositionBuilderAtEnd(ir_builder, bb_site);
	}
	exit.scope = al_arrays.mark();
	return exit;
}

void FunctionLowering::yieldResults (const ResultExit &exit, std::span<LLVMValueRef> values) const {
	for (std::size_t st_index = 0; st_index < values.size(); ++st_index) {
		if (const LLVMValueRef ir_owner = exit.buffers[st_index]) {
			assignArray(ir_owner, exit.types[st_index], values[st_index]);
			values[st_index] = LLVMBuildLoad2(ir_builder, LLVMTypeOf(values[st_index]), ir_owner, "");
		}
	}
	LLVMValueRef ir_result = detail::packResults(ir_builder, values);
	al_arrays.releaseSince(exit.scope);
	LLVMBasicBlockRef bb_from = LLVMGetInsertBlock(ir_builder);
	LLVMBuildBr(ir_builder, exit.block);
	if (exit.phi) LLVMAddIncoming(exit.phi, &ir_result, &bb_from, 1);
}

LLVMValueRef FunctionLowering::lowerDeferred (const cloth::DeferredBinding &binding, const cloth::ResolvedType &view) {
	const cloth::FunctionBlockExpression &block    = *binding.block;
	const ResultView                      types    = bf_body.expressions.at(&block).types;
	ResultExit                            exit     = makeResultExit(types, appendBlock("deferred.end"));
	ResultExit *const                     re_outer = re_deferred;
	re_deferred                                    = &exit;
	lowerStatements(std::get<cloth::BlockBody>(block.declaration.body.value).statements);
	re_deferred = re_outer;
	LLVMPositionBuilderAtEnd(ir_builder, exit.block);
	const LLVMValueRef         ir_result = detail::selectResult(ir_builder, exit.phi, types.size(), binding.resultIndex);
	const cloth::ResolvedType &type      = types[binding.resultIndex];
	return type.nullable() && !view.nullable() ? detail::nullable::payload(ir_builder, ir_result) : ir_result;
}

void FunctionLowering::lowerReturn (const cloth::Expression *expression) {
	const ResultView          types = re_deferred ? re_deferred->types : rv_returns;
	std::vector<LLVMValueRef> v_results;
	if (expression) {
		v_results = lowerValues(*expression, types);
		if (!bf_body.expressions.at(expression).fallsThrough) return;
	}
	if (re_deferred) return yieldResults(*re_deferred, v_results);
	for (std::size_t st_index = 0; st_index < types.size(); ++st_index) {
		if (!mf_functions.valueTypes.ownsBuffers(types[st_index])) continue;
		// Detach an independent buffer before releasing the callee's owners.
		const LLVMTypeRef  ty_value = LLVMTypeOf(v_results[st_index]);
		const LLVMValueRef ir_owner = detail::allocateEntrySlot(ir_builder, ty_value, LLVMConstNull(ty_value));
		assignArray(ir_owner, types[st_index], v_results[st_index]);
		v_results[st_index] = LLVMBuildLoad2(ir_builder, ty_value, ir_owner, "");
	}
	al_arrays.releaseSince({});
	if (const LLVMValueRef ir_result = detail::packResults(ir_builder, v_results))
		LLVMBuildRet(ir_builder, ir_result);
	else
		LLVMBuildRetVoid(ir_builder);
}

LLVMValueRef FunctionLowering::lowerIf (const cloth::IfExpression &conditional, bool fallsThrough, ResultView types) {
	const LLVMBasicBlockRef bb_end = fallsThrough ? appendBlock("if.end") : nullptr;
	if (!types.empty() && !mf_functions.resultType(types))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires representable conditional results",
		                           { { .span = conditional.getSpan(), .text = "unsupported conditional result" } });
	ResultExit exit     = makeResultExit(types, bb_end);
	const auto lowerArm = [&] (const std::vector<cloth::StatementPtr> &statements) {
		lowerStatements(statements, types.empty() ? nullptr : &exit);
		if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) branchOrUnreachable(bb_end);
	};
	for (const cloth::ConditionalBranch &cb_branch : conditional.branches) {
		const ArrayLifetimes::Mark condition    = al_arrays.mark();
		const LLVMValueRef         ir_condition = lowerExpression(*cb_branch.condition);
		al_arrays.endStatement(condition);
		if (!ir_condition) break;
		const LLVMBasicBlockRef bb_then = appendBlock("if.then");
		const LLVMBasicBlockRef bb_else = appendBlock("if.else");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(ir_condition), bb_then, bb_else);
		LLVMPositionBuilderAtEnd(ir_builder, bb_then);
		lowerArm(cb_branch.statements);
		LLVMPositionBuilderAtEnd(ir_builder, bb_else);
	}
	if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) {
		if (conditional.otherwise)
			lowerArm(*conditional.otherwise);
		else
			branchOrUnreachable(bb_end);
	}
	if (bb_end) LLVMPositionBuilderAtEnd(ir_builder, bb_end);
	return exit.phi;
}

LLVMBasicBlockRef FunctionLowering::appendBlock (const char *name) const {
	const LLVMContextRef ctx_context = LLVMGetModuleContext(mf_functions.module);
	const LLVMValueRef   fn_function = LLVMGetBasicBlockParent(LLVMGetInsertBlock(ir_builder));
	return LLVMAppendBasicBlockInContext(ctx_context, fn_function, name);
}

LLVMBasicBlockRef FunctionLowering::branchToNewBlock (const char *name) const {
	const LLVMBasicBlockRef bb_next = appendBlock(name);
	LLVMBuildBr(ir_builder, bb_next);
	LLVMPositionBuilderAtEnd(ir_builder, bb_next);
	return bb_next;
}

LLVMBasicBlockRef FunctionLowering::loopExit (const cloth::LoopStatement &loop) const {
	return bf_body.controlFlow.at(&loop).fallsThrough ? appendBlock("loop.end") : nullptr;
}

void FunctionLowering::branchOnLoopCondition (LLVMValueRef predicate, LLVMBasicBlockRef body, LLVMBasicBlockRef exit) const {
	if (exit)
		LLVMBuildCondBr(ir_builder, predicate, body, exit);
	else
		LLVMBuildBr(ir_builder, body);
}

void FunctionLowering::branchOrUnreachable (const LLVMBasicBlockRef target) const {
	// A statically dead arm can contain a jump whose destination the checker ruled out.
	if (target)
		LLVMBuildBr(ir_builder, target);
	else
		LLVMBuildUnreachable(ir_builder);
}

void FunctionLowering::lowerLoopBody (const cloth::LoopStatement &loop, const cloth::LoopBody &body, LoopBlocks blocks) {
	const cloth::LoopTarget *lt_target = loop.getLoopTarget().get();
	blocks.owners                      = al_arrays.mark();
	m_loopBlocks.emplace(lt_target, blocks);
	lowerStatements(body.statements);
	m_loopBlocks.erase(lt_target);
	if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) branchOrUnreachable(blocks.continuation);
}

void FunctionLowering::lowerWhile (const cloth::WhileStatement &loop) {
	const LLVMBasicBlockRef    bb_test      = branchToNewBlock("while.cond");
	const ArrayLifetimes::Mark condition    = al_arrays.mark();
	const LLVMValueRef         ir_condition = lowerExpression(*loop.condition);
	al_arrays.endStatement(condition);
	if (!ir_condition) return;

	const LLVMBasicBlockRef bb_body = appendBlock("while.body");
	const LoopBlocks        lb_blocks{ .continuation = bb_test, .exit = loopExit(loop) };
	branchOnLoopCondition(sl_scalars.predicate(ir_condition), bb_body, lb_blocks.exit);
	LLVMPositionBuilderAtEnd(ir_builder, bb_body);
	lowerLoopBody(loop, loop.body, lb_blocks);
	if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
}

LLVMBasicBlockRef FunctionLowering::loopContinuation (const cloth::LoopStatement &loop, const cloth::LoopBody &body, const char *name) const {
	const cloth::LoopTarget *lt_target = loop.getLoopTarget().get();
	for (const cloth::StatementPtr &sp_statement : body.statements) {
		const cloth::ControlFlow &cf_flow = bf_body.controlFlow.at(sp_statement.get());
		if (cf_flow.continues.contains(lt_target)) break;
		if (!cf_flow.fallsThrough) return nullptr;
	}
	return appendBlock(name);
}

void FunctionLowering::lowerDoWhile (const cloth::DoWhileStatement &loop) {
	const LLVMBasicBlockRef bb_body = branchToNewBlock("do.body");
	const LoopBlocks        lb_blocks{ .continuation = loopContinuation(loop, loop.body, "do.cond"), .exit = loopExit(loop) };
	lowerLoopBody(loop, loop.body, lb_blocks);
	if (lb_blocks.continuation) {
		LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.continuation);
		const ArrayLifetimes::Mark condition    = al_arrays.mark();
		const LLVMValueRef         ir_condition = lowerExpression(*loop.condition);
		al_arrays.endStatement(condition);
		if (ir_condition) branchOnLoopCondition(sl_scalars.predicate(ir_condition), bb_body, lb_blocks.exit);
	}
	if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
}

void FunctionLowering::lowerFor (const cloth::ForStatement &loop) {
	const cloth::Expression     &e_source  = loop.source.getExpression();
	const cloth::ExpressionInfo &ei_source = bf_body.expressions.at(&e_source);
	if (!ei_source.fallsThrough) {
		// An exit from the source precedes the binding and any jumps belonging to this loop.
		lowerExpression(e_source);
		return;
	}
	const cloth::Iteration &it_loop = bf_body.iterations.at(&loop);
	if (it_loop.kind == cloth::IterationKind::Range) {
		if (!it_loop.element.integer() || bf_body.localTypes.at(&loop.binding.name) != it_loop.element ||
		    !mf_functions.valueTypes.localType(ei_source.types.front()))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM range iteration requires a built-in integer range",
			                           { { .span = loop.source.getSpan(), .text = "unsupported range loop" } });
		return lowerIntegerRange(loop, lowerRange(e_source, it_loop.element), it_loop.element);
	}
	const auto &types      = mf_functions.program.structLayouts;
	const auto  fieldIndex = [&] (const cloth::ResolvedType &owner, const cloth::Symbol *symbol) {
                const auto &fields = types.at(owner).fields;
                return static_cast<unsigned>(std::ranges::find(fields, symbol, &cloth::StructLayout::Field::symbol) - fields.begin());
	};
	const cloth::ResolvedType &container  = it_loop.snapshot ? it_loop.snapshot->types.front() : ei_source.types.front();
	const unsigned             slots      = it_loop.snapshot ? fieldIndex(container, it_loop.slots) : 0;
	const cloth::ResolvedType &rt_source  = it_loop.snapshot ? types.at(container).fields.at(slots).type : container;
	const bool                 b_growable = growable::ownsBuffer(rt_source);
	const LLVMTypeRef          ty_source  = !loop.stepper ? mf_functions.valueTypes.localType(rt_source) : nullptr;
	if (!ty_source || (!b_growable && LLVMGetTypeKind(ty_source) != LLVMArrayTypeKind))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM iteration requires an array with supported element storage",
		                           { { .span = loop.source.getSpan(), .text = "unsupported iteration source" } });
	if (!b_growable && !LLVMGetArrayLength2(ty_source)) {
		lowerExpression(e_source);
		return;
	}
	const cloth::ResolvedType &rt_binding = bf_body.localTypes.at(&loop.binding.name);
	if (!mf_functions.valueTypes.localType(rt_binding))
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported storage type for this loop binding",
		                           { { .span = loop.binding.getSpan(), .text = "unsupported loop binding type" } });

	// Capture the input before the body can modify it. A read-only local already holds an independent buffer.
	ArrayBuffer ab_source{};
	if (it_loop.snapshot) {
		const LLVMValueRef value = lowerUnaryOperator(e_source, *it_loop.snapshot);
		if (!value) return;
		const auto cells  = growable::elements(ir_builder, LLVMBuildExtractValue(ir_builder, value, slots, ""));
		ab_source.address = cells.data;
		ab_source.length  = cells.length;
	} else {
		ab_source = lowerArrayBuffer(e_source, AddressUse::ReadOnly);
	}
	LLVMBasicBlockRef       bb_start = LLVMGetInsertBlock(ir_builder);
	const LLVMBasicBlockRef bb_body  = appendBlock("for.body");
	LoopBlocks              lb_blocks{ .continuation = loopContinuation(loop, loop.body, "for.next"), .exit = loopExit(loop) };
	if (b_growable)
		branchOnLoopCondition(LLVMBuildIsNotNull(ir_builder, ab_source.length, ""), bb_body, lb_blocks.exit);
	else
		LLVMBuildBr(ir_builder, bb_body);
	LLVMPositionBuilderAtEnd(ir_builder, bb_body);
	const LLVMTypeRef  ty_index = LLVMTypeOf(ab_source.length);
	const LLVMValueRef ir_index = LLVMBuildPhi(ir_builder, ty_index, "");
	LLVMValueRef       ir_zero  = LLVMConstNull(ty_index);
	LLVMAddIncoming(ir_index, &ir_zero, &bb_start, 1);
	const auto        storedElement = rows::supported(rt_source) ? rows::openType(rt_source.element()) : rt_source.element();
	const LLVMTypeRef ty_array      = b_growable ? LLVMArrayType2(mf_functions.valueTypes.slotType(storedElement), 0) : ty_source;
	const LLVMValueRef cell = arrayElementAddress(ty_array, ab_source.address, ir_index);
	LLVMValueRef ir_element = b_growable ? mf_functions.valueTypes.loadLocal(ir_builder, storedElement, cell) : LLVMBuildLoad2(ir_builder, LLVMGetElementType(ty_array), cell, "");
	if (it_loop.snapshot) ir_element = LLVMBuildExtractValue(ir_builder, ir_element, fieldIndex(rt_source.element(), it_loop.slotValue), "");
	bindLocal(loop.binding.name, rt_binding, convertValue(ir_element, rows::supported(rt_source) ? storedElement : it_loop.element, rt_binding, e_source),
	          true);
	lowerLoopBody(loop, loop.body, lb_blocks);
	if (lb_blocks.continuation) {
		LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.continuation);
		LLVMValueRef ir_next = LLVMBuildAdd(ir_builder, ir_index, LLVMConstInt(ty_index, 1, false), "");
		LLVMAddIncoming(ir_index, &ir_next, &lb_blocks.continuation, 1);
		const LLVMValueRef ir_more = LLVMBuildICmp(ir_builder, LLVMIntULT, ir_next, ab_source.length, "");
		branchOnLoopCondition(ir_more, bb_body, lb_blocks.exit);
	}
	if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
}

RangeValue FunctionLowering::lowerRange (const cloth::Expression &expression, const cloth::ResolvedType &type) {
	const cloth::ExpressionInfo &ei_range = bf_body.expressions.at(&expression);
	// An inline range supplies the endpoints directly, including for integers wider than a machine word.
	if (const auto *be_range = dynamic_cast<const cloth::BinaryExpression *>(&expression);
	    be_range && ei_range.range == cloth::RangeOperation::Construct && isBuiltinOperation(ei_range))
		return lowerRangeBounds(*be_range, type);
	return RangeValue::unpack(ir_builder, lowerExpression(expression));
}

RangeValue FunctionLowering::lowerRangeBounds (const cloth::BinaryExpression &range, const cloth::ResolvedType &type) {
	const LLVMValueRef ir_start = lowerAs(*range.left, type);
	const LLVMValueRef ir_end   = lowerAs(*range.right, type);
	if (type.floating()) sl_scalars.checkFiniteRangeBounds(ir_start, ir_end, type.width);
	const LLVMTypeRef ty_flag = LLVMInt1TypeInContext(LLVMGetModuleContext(mf_functions.module));
	return { .start = ir_start, .end = ir_end, .inclusive = LLVMConstInt(ty_flag, range.op.getOperator() == cloth::ORangeInclusive, false) };
}

void FunctionLowering::lowerIntegerRange (const cloth::ForStatement &loop, RangeValue range, const cloth::ResolvedType &type) {
	const cloth::Operator          o_step    = loop.stepper ? loop.stepper->op.getOperator() : cloth::OPlusPlus;
	const cloth::BinaryExpression *be_update = loop.stepper ? loop.stepper->compound.get() : nullptr;
	if (loop.stepper) {
		bool b_supported = o_step == cloth::OAssign || o_step == cloth::OPlusPlus || o_step == cloth::OMinusMinus;
		if (be_update) {
			const cloth::ExpressionInfo &ei_update = bf_body.expressions.at(be_update);
			b_supported                            = isBuiltinOperation(ei_update) &&
			              (!ei_update.fallsThrough || (ei_update.resultKind() == cloth::ResultKind::Single && ei_update.types.front() == type));
		}
		if (!b_supported || bf_body.references.at(&loop.stepper->target) != &loop.binding.name)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering,
			                           "LLVM integer range steps support assignment, postfix updates and built-in compound assignments",
			                           { { .span = loop.stepper->span, .text = "unsupported range step" } });
	}

	LLVMValueRef ir_lower = range.start, ir_upper = range.end;
	if (loop.stepper) {
		// An explicit step can traverse bounds written in either order. The written end controls exclusion.
		const LLVMValueRef ir_ascending = sl_scalars.compare(cloth::OLessEqual, range.start, range.end, type);
		ir_lower                        = LLVMBuildSelect(ir_builder, ir_ascending, range.start, range.end, "");
		ir_upper                        = LLVMBuildSelect(ir_builder, ir_ascending, range.end, range.start, "");
	}
	const LLVMValueRef ir_nonempty = sl_scalars.withinRangeEnd(ir_lower, ir_upper, range.inclusive, type);
	if (LLVMIsNull(ir_nonempty)) return;

	LLVMBasicBlockRef       bb_entry = LLVMGetInsertBlock(ir_builder);
	const LLVMBasicBlockRef bb_body  = appendBlock("range.body");
	LoopBlocks const        lb_blocks{ .continuation = loopContinuation(loop, loop.body, "range.next"), .exit = loopExit(loop) };
	branchOnLoopCondition(ir_nonempty, bb_body, lb_blocks.exit);
	LLVMPositionBuilderAtEnd(ir_builder, bb_body);
	const LLVMValueRef ir_counter = LLVMBuildPhi(ir_builder, LLVMTypeOf(range.start), "");
	LLVMAddIncoming(ir_counter, &range.start, &bb_entry, 1);
	const LoweredValue &lv_counter = bindLocal(loop.binding.name, type, ir_counter, true);
	lowerLoopBody(loop, loop.body, lb_blocks);
	if (lb_blocks.continuation) {
		LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.continuation);
		// Capture the counter left by the body before the right operand can change it.
		const LLVMValueRef         ir_current = readValue(lv_counter, type);
		const cloth::Expression   *e_value    = loop.stepper ? loop.stepper->value.get() : nullptr;
		const ArrayLifetimes::Mark step       = al_arrays.mark();
		const LLVMValueRef         ir_amount  = e_value ? lowerAs(*e_value, type) : LLVMConstInt(LLVMTypeOf(ir_current), 1, false);
		al_arrays.endStatement(step);
		if (ir_amount) {
			const cloth::Operator o_operation = be_update ? be_update->op.getOperator() : o_step;
			auto [ir_next, ir_fits]           = sl_scalars.integerRangeStep(o_operation, ir_current, ir_amount, type);
			const LLVMValueRef ir_lowerTest   = sl_scalars.compare(cloth::OLessEqual, ir_lower, ir_next, type);
			const LLVMValueRef ir_upperTest   = loop.stepper ? sl_scalars.compare(cloth::OLessEqual, ir_next, ir_upper, type) :
			                                                   sl_scalars.withinRangeEnd(ir_next, ir_upper, range.inclusive, type);
			LLVMValueRef       ir_inRange     = LLVMBuildAnd(ir_builder, ir_lowerTest, ir_upperTest, "");
			if (loop.stepper) {
				const LLVMValueRef ir_notEnd = sl_scalars.compare(cloth::ONotEqual, ir_next, range.end, type);
				ir_inRange = LLVMBuildAnd(ir_builder, ir_inRange, LLVMBuildOr(ir_builder, range.inclusive, ir_notEnd, ""), "");
			}
			const LLVMValueRef ir_repeat = LLVMBuildAnd(ir_builder, ir_fits, ir_inRange, "");
			if (e_value) {
				const bool         b_additive   = o_operation == cloth::OPlus || o_operation == cloth::OMinus;
				const LLVMValueRef ir_unchanged = b_additive ? LLVMBuildIsNull(ir_builder, ir_amount, "") :
				                                               sl_scalars.compare(cloth::OEqual, ir_current, ir_next, type);
				sl_scalars.guardRangeProgress(ir_unchanged, ir_repeat);
			}
			LLVMBasicBlockRef bb_backedge = LLVMGetInsertBlock(ir_builder);
			LLVMAddIncoming(ir_counter, &ir_next, &bb_backedge, 1);
			branchOnLoopCondition(ir_repeat, bb_body, lb_blocks.exit);
		}
	}
	if (lb_blocks.exit) LLVMPositionBuilderAtEnd(ir_builder, lb_blocks.exit);
}

void FunctionLowering::lowerStatements (const std::vector<cloth::StatementPtr> &statements, const ResultExit *tail) {
	const ArrayLifetimes::Mark scope          = al_arrays.mark();
	bool                       b_fallsThrough = true;
	for (const cloth::StatementPtr &sp_statement : statements) {
		if (!b_fallsThrough) {
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering found an unreachable statement",
			                           { { .span = sp_statement->getSpan(), .text = "unreachable statement" } });
		}
		b_fallsThrough                       = bf_body.controlFlow.at(sp_statement.get()).fallsThrough;
		const ArrayLifetimes::Mark statement = al_arrays.mark();
		if (tail && b_fallsThrough && &sp_statement == &statements.back()) {
			// The checker requires a trailing expression in each continuing value arm.
			const auto               &es_tail   = static_cast<const cloth::ExpressionStatement &>(*sp_statement);
			std::vector<LLVMValueRef> v_results = lowerValues(*es_tail.expression, tail->types);
			yieldResults(*tail, v_results);
		} else {
			lowerStatement(*sp_statement);
		}
		al_arrays.endStatement(statement);
	}
	al_arrays.endScope(scope);
}

void FunctionLowering::receive (const cloth::Statement &statement, const std::vector<cloth::ReceivingTarget> &targets, const cloth::Expression &producer,
                                std::optional<bool> mutableBinding) {
	if (mutableBinding && dynamic_cast<const cloth::FunctionBlockExpression *>(&producer)) return;
	const cloth::ExpressionInfo &info     = bf_body.expressions.at(&producer);
	const LLVMValueRef           ir_value = lowerExpression(producer);
	if (!info.fallsThrough) return;
	// Capture all sources before the first write, including the source of a broadcast assignment.
	std::vector<LLVMValueRef> v_sources;
	v_sources.reserve(info.types.size());
	for (std::size_t st_index = 0; st_index < info.types.size(); ++st_index) {
		v_sources.push_back(snapshot(info.types[st_index], detail::selectResult(ir_builder, ir_value, info.types.size(), st_index)));
	}
	for (std::size_t st_index = 0; st_index < targets.size(); ++st_index) {
		const auto *named = std::get_if<cloth::ReceivingTarget::Named>(&targets[st_index].value);
		if (!named) continue;
		const std::optional<LoweredValue> lv_target = mutableBinding ? std::nullopt : std::optional{ mutableTarget(statement, named->token) };
		const cloth::ResolvedType        &type      = lv_target ? lv_target->type : bf_body.localTypes.at(&named->token);
		if (!mf_functions.valueTypes.localType(type))
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering requires a supported binding type",
			                           { { .span = named->token.getSpan(), .text = "unsupported result binding" } });
		const std::size_t  st_source = info.types.size() == 1 ? 0 : st_index;
		const LLVMValueRef ir_result = convertValue(v_sources[st_source], info.types[st_source], type, resultSource(producer, st_source));
		if (mutableBinding) {
			bindLocal(named->token, type, ir_result, *mutableBinding);
			continue;
		}
		guardBindingConstraint(named->token, ir_result);
		if (growable::ownsBuffer(type))
			assignArray(lv_target->operand, type, ir_result, lv_target->witness);
		else
			mf_functions.valueTypes.storeLocal(ir_builder, type, lv_target->operand, ir_result, lv_target->place, lv_target->witness);
	}
}

void FunctionLowering::lowerStatement (const cloth::Statement &statement) {
	const auto saved  = rc_write;
	const auto checks = bf_body.writeChecks.find(&statement);
	rc_write          = checks == bf_body.writeChecks.end() ? cloth::ReceiverChecks{} : checks->second;
	lowerStatementBody(statement);
	rc_write = saved;
}

void FunctionLowering::lowerStatementBody (const cloth::Statement &statement) {
	if (const auto selected = bf_body.writes.find(&statement); selected != bf_body.writes.end()) {
		const auto &[target, right] = cloth::updateOperands(statement);
		if (selected->second.indexed) {
			const auto &index = static_cast<const cloth::IndexExpression &>(*target);
			if (const auto *write = dynamic_cast<const cloth::ElementAssignmentStatement *>(&statement))
				lowerIndexed(index, *selected->second.indexed, selected->second, &write->op, right.get(), write->compound.get());
			else {
				const auto &field = static_cast<const cloth::FieldWriteStatement &>(statement);
				lowerIndexed(index, *selected->second.indexed, selected->second, &field.op, right.get(), field.compound.get());
			}
		} else {
			lowerSelectedUpdate(*target, memberReceiver(*target), right.get(), selected->second);
		}
		return;
	}
	if (const auto *group = dynamic_cast<const cloth::BindingGroupDeclaration *>(&statement))
		return receive(statement, group->targets, *group->initializer, group->isMutable);
	if (const auto *group = dynamic_cast<const cloth::MultiAssignmentStatement *>(&statement))
		return receive(statement, group->targets, *group->value, std::nullopt);
	if (const auto *bd_binding = dynamic_cast<const cloth::BindingDeclaration *>(&statement)) return lowerBinding(*bd_binding);
	if (const auto *as_write = dynamic_cast<const cloth::AssignmentStatement *>(&statement)) return lowerAssignment(*as_write);
	if (const auto *ea_write = dynamic_cast<const cloth::ElementAssignmentStatement *>(&statement); ea_write && !bf_body.writes.contains(ea_write))
		return lowerElementAssignment(*ea_write->target, ea_write->op.getOperator(), ea_write->value.get(), ea_write->compound.get());
	if (const auto *fw_write = dynamic_cast<const cloth::FieldWriteStatement *>(&statement)) return lowerFieldWrite(*fw_write);
	if (const auto *us_update = dynamic_cast<const cloth::UpdateStatement *>(&statement))
		return lowerUpdate(mutableTarget(*us_update, us_update->name), *us_update->target, us_update->op.getOperator(), &us_update->name);
	if (const auto *rs_return = dynamic_cast<const cloth::ReturnStatement *>(&statement)) return lowerReturn(rs_return->value.get());
	if (const auto *ws_loop = dynamic_cast<const cloth::WhileStatement *>(&statement)) return lowerWhile(*ws_loop);
	if (const auto *ds_loop = dynamic_cast<const cloth::DoWhileStatement *>(&statement)) return lowerDoWhile(*ds_loop);
	if (const auto *fs_loop = dynamic_cast<const cloth::ForStatement *>(&statement)) return lowerFor(*fs_loop);
	if (const auto *lj_jump = dynamic_cast<const cloth::LoopJumpStatement *>(&statement)) {
		const LoopBlocks &lb_blocks = m_loopBlocks.at(bf_body.jumpTargets.at(lj_jump));
		al_arrays.releaseSince(lb_blocks.owners);
		return branchOrUnreachable(lj_jump->isContinue() ? lb_blocks.continuation : lb_blocks.exit);
	}
	if (const auto *es_statement = dynamic_cast<const cloth::ExpressionStatement *>(&statement)) {
		lowerExpression(*es_statement->expression);
		return;
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering does not support this statement",
	                           { { .span = statement.getSpan(), .text = "unsupported statement" } });
}

const cloth::StateSelection &FunctionLowering::stateSelection (const cloth::Symbol &symbol, const cloth::ResolvedType &host) const {
	return mf_functions.program.dispatchTables.at(host).states.at(symbol.name.getNameKey());
}

void FunctionLowering::enterState (LLVMValueRef self, const cloth::StateSelection &state, const cloth::Expression *payload) {
	const LLVMContextRef    context = LLVMGetModuleContext(mf_functions.module);
	const LLVMTargetDataRef layout  = LLVMGetModuleDataLayout(mf_functions.module);
	const LLVMTypeRef       word    = LLVMIntPtrTypeInContext(context, layout);
	LLVMTypeRef             stored  = nullptr;
	LLVMValueRef            value   = nullptr;
	if (payload) {
		stored = mf_functions.valueTypes.localType(state.payload);
		if (!stored)
			throw cde::ClothDiagnostic(Code::UnsupportedLowering, "State payload has no native representation",
			                           { { .span = payload->getSpan(), .text = "unsupported state payload" } });
		value = lowerAs(*payload, state.payload);
		if (!value) return;
		value = snapshot(state.payload, value);
	}
	const LLVMValueRef address = detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::Enter,
	                                                { self, mf_functions.dispatch.stateTag(*state.selection),
	                                                  LLVMConstInt(word, stored ? std::max<std::uint64_t>(1, LLVMABISizeOfType(layout, stored)) : 0, false),
	                                                  LLVMConstInt(word, stored ? LLVMABIAlignmentOfType(layout, stored) : 1, false),
	                                                  mf_functions.dispatch.payloadDisposer(mf_functions, state.payload) });
	if (stored) {
		if (mf_functions.valueTypes.ownsBuffers(state.payload))
			assignArray(address, state.payload, value);
		else
			LLVMBuildStore(ir_builder, value, address);
	}
	for (const auto &group : state.definition->members | std::views::values) {
		for (const cloth::Symbol &member : group) {
			if (member.kind != cloth::SymbolKind::StateInitializer) continue;
			const LLVMValueRef init = mf_functions.declareMember({ .symbol = &member, .owner = state.owner });
			LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(init), init, &self, 1, "");
		}
	}
}

void FunctionLowering::initializeClass (const cloth::ClassDeclaration &decl) {
	for (const cloth::ClassParentClause &parent : decl.parents) {
		const auto selected = bf_body.parentConstructors.find(&parent);
		if (selected == bf_body.parentConstructors.end()) continue;
		constexpr std::vector<cloth::CallArgument> empty;
		auto arguments = lowerArguments(parent.constructorArguments ? *parent.constructorArguments : empty, selected->second);
		if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return;
		invokeConstructor(selected->second, std::move(arguments), ir_self);
	}
	const detail::ClassStorage &layout = mf_functions.objects.layout(rt_self);
	for (const auto *field : layout.fields) {
		const cloth::ResolvedType &fieldType = mf_functions.objects.fieldType(layout, *field);
		LLVMValueRef               value     = nullptr;
		if (const auto *parameter = std::get_if<const cloth::ClassParameterDeclaration *>(&field->declaration))
			value = readValue(*findLocal(&(*parameter)->parameter.name), fieldType);
		else
			value = lowerAs(*std::get<const cloth::ClassFieldDeclaration *>(field->declaration)->initializer, fieldType);
		if (!value) return;
		const LoweredValue destination = objectField(*field, { .handle = ir_self, .directSelf = true });
		if (growable::ownsBuffer(fieldType))
			assignArray(destination.operand, fieldType, value);
		else
			mf_functions.valueTypes.initializeSlot(ir_builder, fieldType, destination.operand, value, ir_self);
	}
	const auto &table = mf_functions.program.dispatchTables.at(rt_self);
	if (table.initialState) {
		const LLVMValueRef begin    = detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::BeginInitial,
		                                                 { ir_self, mf_functions.objects.typeTag(rt_self) });
		const auto         activate = appendBlock("state.initial"), done = appendBlock("state.ready");
		LLVMBuildCondBr(ir_builder, sl_scalars.predicate(begin), activate, done);
		LLVMPositionBuilderAtEnd(ir_builder, activate);
		const auto        &selection = stateSelection(*table.initialState, rt_self);
		const LLVMValueRef initial   = mf_functions.declareMember({ .symbol = selection.selection, .owner = selection.owner });
		LLVMBuildCall2(ir_builder, LLVMGlobalGetValueType(initial), initial, &ir_self, 1, "");
		LLVMBuildBr(ir_builder, done);
		LLVMPositionBuilderAtEnd(ir_builder, done);
	}
	lowerReturn(nullptr);
}

void FunctionLowering::lowerLibraryIntrinsic (cloth::LibraryIntrinsic intrinsic, LLVMValueRef function) {
	using Operation                   = detail::ObjectOperation;
	using Intrinsic                   = cloth::LibraryIntrinsic;
	const LLVMContextRef      context = LLVMGetModuleContext(mf_functions.module);
	std::vector<LLVMValueRef> operands(LLVMCountParams(function));
	LLVMGetParams(function, operands.data());
	if (auto *const result = bl_builtins.textIntrinsic(intrinsic, LLVMGetReturnType(LLVMGlobalGetValueType(function)), operands)) {
		al_arrays.releaseSince({});
		LLVMBuildRet(ir_builder, result);
		return;
	}
	if (const auto errorCases = cloth::fileErrorCases(intrinsic); !errorCases.empty()) {
		const bool        reading    = intrinsic == Intrinsic::FileRead;
		const LLVMTypeRef statusType = LLVMInt32TypeInContext(context);
		LLVMValueRef      bytes = nullptr, status = nullptr;
		LLVMTypeRef       descriptor = nullptr;
		if (reading) {
			descriptor = mf_functions.valueTypes.localType(di_function.returns.front().element());
			bytes      = storeInEntrySlot(LLVMConstNull(descriptor));
			status     = bl_builtins.call("cloth_rt_file_read", statusType, { ir_self, operands[1], bytes });
		} else if (intrinsic == Intrinsic::FileOpen || intrinsic == Intrinsic::FileOpenWrite) {
			const char *runtime = intrinsic == Intrinsic::FileOpen ? "cloth_rt_file_open" : "cloth_rt_file_open_write";
			status = bl_builtins.call(runtime, statusType, { ir_self, storeInEntrySlot(operands[1]) });
		} else if (intrinsic == Intrinsic::FileWrite) {
			status = bl_builtins.call("cloth_rt_file_write", statusType, { ir_self, storeInEntrySlot(operands[1]) });
		} else if (intrinsic == Intrinsic::FileSeek) {
			status = bl_builtins.call("cloth_rt_file_seek", statusType, { ir_self, operands[1] });
		} else {
			const char *runtime = intrinsic == Intrinsic::FileClose ? "cloth_rt_file_close" : "cloth_rt_file_close_checked";
			status = bl_builtins.call(runtime, statusType, { ir_self });
		}
		const auto                errorType = di_function.returns.back().element();
		const auto               &cases     = cloth::semantic::enumeration(errorType)->cases;
		const LLVMTypeRef         tag       = sl_scalars.type(errorType);
		std::vector<LLVMValueRef> tags{ LLVMConstNull(tag) };
		for (const auto name : errorCases) {
			const auto entry = std::ranges::find_if(cases, [&] (const auto &error) { return error.name.getNameKey() == name; });
			tags.push_back(LLVMConstInt(tag, static_cast<unsigned>(entry - cases.begin()), false));
		}
		const LLVMValueRef        table     = LLVMConstArray2(tag, tags.data(), tags.size());
		LLVMValueRef              indices[] = { bl_builtins.number(32, 0), status };
		const LLVMValueRef        address   = LLVMBuildGEP2(ir_builder, LLVMTypeOf(table), storeInEntrySlot(table), indices, 2, "");
		const LLVMValueRef        error     = detail::nullable::pack(ir_builder, LLVMBuildLoad2(ir_builder, tag, address, ""),
		                                                             sl_scalars.boolean(LLVMBuildIsNotNull(ir_builder, status, "")));
		std::vector<LLVMValueRef> results;
		if (reading)
			results.push_back(detail::nullable::pack(ir_builder, LLVMBuildLoad2(ir_builder, descriptor, bytes, ""),
			                                         sl_scalars.boolean(LLVMBuildIsNull(ir_builder, status, ""))));
		results.push_back(error);
		al_arrays.releaseSince({});
		LLVMBuildRet(ir_builder, detail::packResults(ir_builder, results));
		return;
	}
	const auto returnOptional = [&] (const char *runtime) {
		const LLVMTypeRef  payload = mf_functions.valueTypes.localType(di_function.returns.front().element());
		const LLVMValueRef slot    = storeInEntrySlot(LLVMConstNull(payload));
		const LLVMValueRef present = bl_builtins.call(runtime, LLVMInt8TypeInContext(context), { slot, storeInEntrySlot(operands.front()) });
		const LLVMValueRef result  = detail::nullable::pack(ir_builder, LLVMBuildLoad2(ir_builder, payload, slot, ""), present);
		al_arrays.releaseSince({});
		LLVMBuildRet(ir_builder, result);
	};
	switch (intrinsic) {
	case Intrinsic::DecodeUtf8:
		return returnOptional("cloth_rt_decode_utf8");
	case Intrinsic::ConsoleReadLine:
		return returnOptional("cloth_rt_text_input");
	case Intrinsic::PathReadDirectory:
		return returnOptional("cloth_rt_path_read_directory");
	case Intrinsic::PathDirectoryStatus:
		LLVMBuildRet(ir_builder, bl_builtins.call("cloth_rt_path_directory_status", LLVMInt32TypeInContext(context),
		                                          { storeInEntrySlot(operands.front()) }));
		return;
	case Intrinsic::ConsoleWrite:
		bl_builtins.call("cloth_rt_text_write", LLVMVoidTypeInContext(context), { storeInEntrySlot(operands.front()), bl_builtins.number(8, 0) });
		break;
	case Intrinsic::ConsoleWriteError:
		bl_builtins.call("cloth_rt_text_write_error", LLVMVoidTypeInContext(context), { storeInEntrySlot(operands.front()) });
		break;
	case Intrinsic::IntegerLeadingZeros:
	case Intrinsic::IntegerTrailingZeros:
		LLVMBuildRet(ir_builder, bl_builtins.integerZeros(ir_self, intrinsic == Intrinsic::IntegerLeadingZeros));
		return;
	case Intrinsic::IntegerToStringRadix:
		LLVMBuildRet(ir_builder, bl_builtins.integerText(rt_self, ir_self, LLVMGetParam(function, 1)));
		return;
	case Intrinsic::FloatAbs:
		LLVMBuildRet(ir_builder, bl_builtins.floatAbs(ir_self));
		return;
	case Intrinsic::FloatFormat:
		LLVMBuildRet(ir_builder, bl_builtins.floatText(rt_self, ir_self));
		return;
	case Intrinsic::MathSin:
		LLVMBuildRet(ir_builder, bl_builtins.callMath("sin", { operands[0] }));
		return;
	case Intrinsic::MathCos:
		LLVMBuildRet(ir_builder, bl_builtins.callMath("cos", { operands[0] }));
		return;
	case Intrinsic::MathTan:
		LLVMBuildRet(ir_builder, bl_builtins.callMath("tan", { operands[0] }));
		return;
	case Intrinsic::MathAtan2:
		LLVMBuildRet(ir_builder, bl_builtins.callMath("atan2", { operands[0], operands[1] }));
		return;
	case Intrinsic::NumericOrdered:
		LLVMBuildRet(ir_builder,
		             detail::objectCall(ir_builder, mf_functions.module, Operation::NumberOrdered, { operands[0], operands[1], operands[2] }));
		return;
	case Intrinsic::NumericError: {
		const auto message = detail::string_value::bytes(ir_builder, LLVMGetParam(function, 0));
		bl_builtins.call("cloth_rt_error_bytes", LLVMVoidTypeInContext(context), { message.data, message.length });
		LLVMBuildUnreachable(ir_builder);
		return;
	}
	case Intrinsic::OwnershipAcquire:
		detail::objectCall(ir_builder, mf_functions.module, Operation::Acquire, { ir_self, LLVMGetParam(function, 1) });
		break;
	case Intrinsic::OwnershipRelease:
		detail::objectCall(ir_builder, mf_functions.module, Operation::Release, { ir_self, LLVMGetParam(function, 1) });
		break;
	case Intrinsic::OwnershipDelete:
		detail::objectCall(ir_builder, mf_functions.module, Operation::Delete, { LLVMGetParam(function, 1), ir_self });
		break;
	case Intrinsic::OwnershipCheckMutation:
		detail::objectCall(ir_builder, mf_functions.module, Operation::CheckMutation, { ir_self });
		break;
	case Intrinsic::OwnershipSetCleanup:
		detail::objectCall(ir_builder, mf_functions.module, Operation::SetCleanup, { ir_self, LLVMGetParam(function, 1) });
		break;
	default:
		throw cde::ClothDiagnostic(Code::UnsupportedLowering, "This library intrinsic has no native implementation");
	}
	lowerReturn(nullptr);
}

void FunctionLowering::lowerFunction (const detail::FunctionBodyToEmit &body) {
	const LLVMValueRef function = body.function;
	const unsigned     offset   = detail::hasObjectReceiver(*body.symbol, body.defaultParameter.has_value()) ? 1u : 0u;
	if (offset) {
		ir_self = LLVMGetParam(function, 0);
		if (mf_functions.program.structLayouts.contains(rt_self)) {
			lv_self.emplace(LoweredValue{ .operand = LLVMBuildExtractValue(ir_builder, ir_self, 0, ""),
			                              .type    = rt_self,
			                              .storage = ValueStorage::MutableSlot,
			                              .owner   = { .handle     = LLVMBuildExtractValue(ir_builder, ir_self, 1, ""),
			                                           .permission = LLVMBuildExtractValue(ir_builder, ir_self, 2, "") } });
		}
	}
	if (body.host) {
		const auto &symbol = *body.symbol;
		if (symbol.kind == cloth::SymbolKind::State || symbol.kind == cloth::SymbolKind::StateAttachment) {
			const cloth::StateSelectionDeclaration *declaration =
			        symbol.kind == cloth::SymbolKind::StateAttachment ? std::get<const cloth::StateAttachmentDeclaration *>(symbol.declaration) :
			                                                            dynamic_cast<const cloth::StateSelectionDeclaration *>(
			                                                                    std::get<const cloth::StateBodyDeclaration *>(symbol.declaration));
			if (!declaration || !declaration->initial)
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "Missing default state initializer",
				                           { { .span = symbol.name.getSpan(), .text = "default state selected here" } });
			enterState(ir_self, stateSelection(symbol, rt_self), declaration->initial->payload.get());
			if (!LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) lowerReturn(nullptr);
			return;
		}
		const auto &selection = stateSelection(*mf_functions.program.declarations.at(&symbol).owner, rt_self);
		if (selection.payload != cloth::ResolvedType(cloth::KVoid)) {
			const LLVMTypeRef stored = mf_functions.valueTypes.localType(selection.payload);
			if (!stored)
				throw cde::ClothDiagnostic(Code::UnsupportedLowering, "State payload has no native representation",
				                           { { .span = selection.selection->name.getSpan(), .text = "unsupported state payload" } });
			const LLVMValueRef address = detail::objectCall(ir_builder, mf_functions.module, detail::ObjectOperation::Payload,
			                                                { ir_self, mf_functions.dispatch.stateTag(*selection.selection) });
			ir_statePayload            = snapshot(selection.payload, LLVMBuildLoad2(ir_builder, stored, address, ""));
		}
		if (symbol.kind == cloth::SymbolKind::StateInitializer)
			return lowerBody(std::get<const cloth::StateInitializerDeclaration *>(symbol.declaration)->body);
	}
	// Native helpers read the incoming operands directly.
	if (di_function.intrinsic && !body.defaultParameter) return lowerLibraryIntrinsic(*di_function.intrinsic, function);
	const auto       &signature = *std::get<const cloth::CallableSignature *>(body.symbol->declaration);
	if (const auto *implementation = signature.executableBody(); implementation && std::holds_alternative<cloth::CInteropBody>(implementation->value)) {
		if (!mf_functions.program.cInteropUnits.contains(di_function.file))
			throw cde::ClothDiagnostic(Code::InvalidCBinding, "This C binding must be called through its provider's public function",
			                           { { .span = body.symbol->name.getSpan(), .text = "C binding in another native module" } });
		// Keep a valid definition until Clang supplies the target ABI for this call.
		LLVMBuildUnreachable(ir_builder);
		return;
	}
	const auto       *primary   = dynamic_cast<const cloth::PrimaryConstructorDeclaration *>(&signature);
	const std::size_t st_count  = body.defaultParameter.value_or(signature.parameters.size());
	for (std::size_t st_index = 0; st_index < st_count; ++st_index) {
		const cloth::ParameterDeclaration &pd_parameter = signature.parameters[st_index];
		const LoweredValue                &input        = bindLocal(pd_parameter.name, di_function.parameters.at(st_index),
		                                                            LLVMGetParam(function, static_cast<unsigned>(st_index) + offset),
		                                                            !body.defaultParameter && pd_parameter.isMutable());
		if (primary && !body.defaultParameter) m_locals.emplace(&primary->owner->parameters[st_index].parameter.name, input);
	}
	if (body.defaultParameter) {
		rv_returns = ResultView(di_function.parameters).subspan(st_count, 1);
		return lowerReturn(signature.parameters.at(st_count).defaultValue.get());
	}
	if (primary) return initializeClass(*primary->owner);
	if (const auto *secondary = dynamic_cast<const cloth::ConstructorDeclaration *>(&signature)) {
		const auto &delegation = secondary->delegation;
		const auto &selected   = bf_body.expressions.at(&delegation);
		auto        args       = lowerArguments(delegation.suppliedArguments, selected);
		if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return;
		invokeConstructor(selected, std::move(args), ir_self);
	}
	lowerBody(*signature.executableBody());
}

void FunctionLowering::lowerBody (const cloth::FunctionBody &body) {
	if (const cloth::ExpressionBody *eb_body = std::get_if<cloth::ExpressionBody>(&body.value)) {
		return lowerReturn(eb_body->expression.get());
	}
	if (const cloth::BlockBody *bb_body = std::get_if<cloth::BlockBody>(&body.value)) {
		lowerStatements(bb_body->statements);
		if (LLVMGetBasicBlockTerminator(LLVMGetInsertBlock(ir_builder))) return;
		if (LLVMGetTypeKind(LLVMGetReturnType(LLVMGlobalGetValueType(LLVMGetBasicBlockParent(LLVMGetInsertBlock(ir_builder))))) == LLVMVoidTypeKind) {
			al_arrays.releaseSince({});
			LLVMBuildRetVoid(ir_builder);
			return;
		}
	}
	throw cde::ClothDiagnostic(Code::UnsupportedLowering, "LLVM lowering could not emit a return for this function body",
	                           { { .span = body.getSpan(), .text = "unsupported function body" } });
}

void lowerProgram (const cloth::CheckedProgram &program, LLVMModuleRef module, const CInputs &inputs) {
	if (!program.entryPoint && !program.nativeModules.contains(0)) {
		throw cde::ClothDiagnostic(Code::InvalidCompilationRequest, "LLVM lowering requires a checked executable or a named library");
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
			const detail::FunctionBodyToEmit body = mf_functions.pending[st_index];
			LLVMPositionBuilderAtEnd(ir_builder.get(), LLVMAppendBasicBlockInContext(ctx_context, body.function, "entry"));
			FunctionLowering fl_function(mf_functions, ir_builder.get(), body);
			fl_function.lowerFunction(body);
		}
		mf_functions.dispatch.resolve(mf_functions);
	} while (st_index < mf_functions.pending.size());
	mf_functions.dispatch.finish();
	// Only Cloth entry points own a text-indexing scope. Wrap their returns after C bodies have been filled in.
	const auto entries = mf_functions.textIndexingEntries();
	detail::compileCInterop(program, inputs, LLVMGetTarget(module), &mf_functions);
	mf_functions.scopeTextIndexing(ir_builder.get(), entries);
}

void checkLLVMResult (LLVMBool failed, char *message, Code code, const char *operation) {
	const Message msg_detail(message, LLVMDisposeMessage);
	if (failed) {
		throw cde::ClothDiagnostic(code, msg_detail && *msg_detail ? std::format("{}\n{}", operation, msg_detail.get()) : std::string(operation));
	}
}

std::string normalizedTriple (const std::string &triple) {
	const Message normalized(LLVMNormalizeTargetTriple(triple.c_str()), LLVMDisposeMessage);
	return normalized.get();
}
}

std::string toolchainTriple (unsigned sizeBits) {
	std::string s_triple(CLOTH_TOOLCHAIN_TRIPLE);
#if defined(__i386__) || defined(__x86_64__)
	// Only replace the architecture when switching widths. The vendor, OS, and ABI come from Cloth's toolchain.
	const unsigned u_archBits = s_triple.starts_with("x86_64") || s_triple.starts_with("amd64") ? 64u : 32u;
	if (sizeBits != u_archBits) s_triple.replace(0, s_triple.find('-'), sizeBits == 32 ? "i686" : "x86_64");
#else
	if (sizeBits != sizeof(void *) * CHAR_BIT) {
		throw cde::ClothDiagnostic(Code::UnsupportedTarget, std::format("The {} toolchain has no configured {}-bit target", s_triple, sizeBits));
	}
#endif
	return normalizedTriple(s_triple);
}

namespace {
TargetMachine createTargetMachine (const std::string_view targetTriple, const unsigned sizeBits) {
	static const bool b_initialized = LLVMInitializeNativeTarget() == 0 && LLVMInitializeNativeAsmPrinter() == 0;
	if (!b_initialized) throw cde::ClothDiagnostic(Code::LlvmInitialization, "LLVM could not initialize the native target and assembly printer");

	if (targetTriple.find('\0') != std::string_view::npos) throw cde::ClothDiagnostic(Code::LlvmTarget, "A target triple contains a null byte");
	const std::string s_triple = targetTriple.empty() ? toolchainTriple(sizeBits) : normalizedTriple(std::string(targetTriple));
	LLVMTargetRef     t_target = nullptr;
	char             *s_error  = nullptr;
	const LLVMBool    b_failed = LLVMGetTargetFromTriple(s_triple.c_str(), &t_target, &s_error);
	checkLLVMResult(b_failed, s_error, Code::LlvmTarget, "LLVM target lookup failed");

	// References to constant data must also link into position-independent executables.
	TargetMachine tm_machine(LLVMCreateTargetMachine(t_target, s_triple.c_str(), "", "", LLVMCodeGenLevelNone, LLVMRelocPIC, LLVMCodeModelDefault),
	                         LLVMDisposeTargetMachine);
	if (!tm_machine) throw cde::ClothDiagnostic(Code::LlvmTarget, std::format("LLVM could not create a target machine for '{}'", s_triple));
	return tm_machine;
}

void configureModule (LLVMModuleRef module, LLVMTargetMachineRef machine, const cloth::TargetLayout &checkedLayout) {
	const Message    s_triple(LLVMGetTargetMachineTriple(machine), LLVMDisposeMessage);
	const TargetData td_layout(LLVMCreateTargetDataLayout(machine), LLVMDisposeTargetData);
	const unsigned   u_pointerBits = LLVMPointerSize(td_layout.get()) * CHAR_BIT;
	if (u_pointerBits != checkedLayout.sizeBits) {
		throw cde::ClothDiagnostic(Code::AbiLayout, std::format("Target '{}' uses {}-bit pointers. The program was checked for {}-bit pointers",
		                                                        s_triple.get(), u_pointerBits, checkedLayout.sizeBits));
	}
	// Check the native integer alignment classes and the stride of the widest Cloth integer.
	for (const unsigned u_width : { 8u, 16u, 32u, 64u, 128u, cloth::MAX_INTEGER_BITS }) {
		const LLVMTypeRef          ty_int = LLVMIntTypeInContext(LLVMGetModuleContext(module), u_width);
		const cloth::StorageLayout sl_actual{ .size      = LLVMABISizeOfType(td_layout.get(), ty_int),
			                              .alignment = LLVMABIAlignmentOfType(td_layout.get(), ty_int) };
		if (const cloth::StorageLayout sl_expected = checkedLayout.integerStorage(u_width); sl_actual != sl_expected) {
			throw cde::ClothDiagnostic(
			        Code::AbiLayout,
			        std::format("Target '{}' gives i{} size {} and alignment {}. The checked layout requires size {} and alignment {}",
			                    s_triple.get(), u_width, sl_actual.size, sl_actual.alignment, sl_expected.size, sl_expected.alignment));
		}
	}
	LLVMSetTarget(module, s_triple.get());
	LLVMSetModuleDataLayout(module, td_layout.get());
}

}

LoweredModule::LoweredModule (const cloth::CheckedProgram &program, std::string_view targetTriple, const CInputs &inputs) :
        ctx_context(LLVMContextCreate(), LLVMContextDispose),
        tm_machine(createTargetMachine(targetTriple, program.layout.sizeBits)),
        mod_module(LLVMModuleCreateWithNameInContext("cloth", ctx_context.get()), LLVMDisposeModule) {
	configureModule(mod_module.get(), tm_machine.get(), program.layout);
	lowerProgram(program, mod_module.get(), inputs);
}

LLVMModuleRef LoweredModule::get () const {
	return mod_module.get();
}

void LoweredModule::verify () const {
	char          *s_error  = nullptr;
	const LLVMBool b_failed = LLVMVerifyModule(get(), LLVMReturnStatusAction, &s_error);
	checkLLVMResult(b_failed, s_error, Code::InvalidIr, "LLVM module verification failed");
}

std::vector<std::byte> LoweredModule::emit (const EmitKind kind) const {
	verify();

	if (kind == EmitKind::LlvmIr) {
		const Message ir(LLVMPrintModuleToString(get()), LLVMDisposeMessage);
		if (!ir) throw cde::ClothDiagnostic(Code::LlvmEmission, "LLVM could not print the module");
		const auto bytes = std::as_bytes(std::span{ std::string_view(ir.get()) });
		return { bytes.begin(), bytes.end() };
	}

	const LLVMCodeGenFileType fileType  = kind == EmitKind::Assembly ? LLVMAssemblyFile : LLVMObjectFile;
	char                     *s_error   = nullptr;
	LLVMMemoryBufferRef       mb_output = nullptr;
	const LLVMBool            b_failed  = LLVMTargetMachineEmitToMemoryBuffer(tm_machine.get(), get(), fileType, &s_error, &mb_output);
	const MemoryBuffer        buffer(mb_output, LLVMDisposeMemoryBuffer);
	checkLLVMResult(b_failed, s_error, Code::LlvmEmission, "LLVM code emission failed");
	if (!buffer || LLVMGetBufferSize(buffer.get()) == 0) {
		throw cde::ClothDiagnostic(Code::LlvmEmission, "LLVM returned empty output");
	}
	const auto *p_bytes = reinterpret_cast<const std::byte *>(LLVMGetBufferStart(buffer.get()));
	return { p_bytes, p_bytes + LLVMGetBufferSize(buffer.get()) };
}

std::vector<std::byte> emit (const cloth::CheckedProgram &program, EmitKind kind, std::string_view targetTriple, const CInputs &inputs) {
	return LoweredModule(program, targetTriple, inputs).emit(kind);
}

std::vector<std::byte> emitObject (const cloth::CheckedProgram &program, std::string_view targetTriple) {
	return emit(program, EmitKind::Object, targetTriple);
}

}
