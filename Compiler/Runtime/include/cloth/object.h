// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef CLOTH_RUNTIME_OBJECT_H
#define CLOTH_RUNTIME_OBJECT_H

#include <stddef.h>
#include <stdint.h>

#include "abi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ClothDestructor)(uint64_t self);
typedef void (*ClothObjectGuard)(uint64_t self, const ClothDiagnosticSite *site);

// Compiler-generated links live alongside the borrowed storage descriptor.
// Each link identifies either a struct slot or the concrete class handle.
typedef struct ClothInvariant {
	const struct ClothInvariant *outer;
	void (*check)(const void *storage, const ClothDiagnosticSite *site);
	const void *storage;
	uint64_t    object;
} ClothInvariant;

CLOTH_RT_API(void, clothRtCheckInvariants, check_invariants_at, const ClothInvariant *const *owners, size_t count, const ClothDiagnosticSite *site);
CLOTH_RT_API(void, clothRtObjectGuard, object_guard_at, uint64_t self, ClothObjectGuard check, const ClothDiagnosticSite *site);
CLOTH_RT_API(void, clothRtObjectBeginChange, object_begin_change, uint64_t self);
CLOTH_RT_API(void, clothRtObjectEndChange, object_end_change_at, uint64_t self, const ClothDiagnosticSite *site);

typedef void (*ClothDispose)(void *storage);
typedef void (*ClothMembers)(void *storage, void *context);
typedef void (*ClothMethod)(void);
typedef void (*ClothResourceOperation)(void **resource, void *argument);

// Access modes carried by a borrowed storage address.
enum ClothBorrowAccess {
	ClothBorrowOrdinary      = 0,
	ClothBorrowDirectSelf    = 1,
	ClothBorrowHeapCell      = 2,
	ClothBorrowArrayReceiver = 3,
	ClothBorrowObjectField   = 4,
	ClothBorrowSelfField     = 5,
	ClothBorrowMember        = 8,  // flag on a struct field, array element or heap payload
	ClothRequireMember       = 16, // skip indirect stores to other locations
	ClothBorrowLocal         = 32  // owner points at the local's cleanup slot
};

// Keep in sync with lowering.aggregate_ownership.
enum ClothMemberAction {
	ClothCollect, ClothInstall, ClothOffer, ClothProtect, ClothReceive, ClothExtract,
	ClothPass, ClothClaim, ClothLocate, ClothExpose, ClothReserve, ClothSelect,
	ClothMarkReturn, ClothClearReturn, ClothProtectProjection
};

typedef struct {
	const void *views[3]; // Concrete numeric type, standard Number interface, terminator.
	size_t      bytes;
	uint8_t (*equal)(const void *, const void *);
} ClothNumberType;

typedef uint8_t (*ClothNumberLess)(const void *, const void *);

typedef struct {
	ClothNumberType type;
	ClothNumberLess less;
} ClothOrderedNumberType;

// Keep the C names used by existing clients of this header.
typedef ClothDestructor        CLOTH_C_NAME(destructor);
typedef ClothDispose           CLOTH_C_NAME(dispose);
typedef ClothMethod            CLOTH_C_NAME(method);
typedef ClothResourceOperation CLOTH_C_NAME(resource_operation);

typedef struct CLOTH_C_NAME(state) {
	const void        *tag;
	const ClothMethod *methods;
} ClothState;

typedef struct CLOTH_C_NAME(dispatch) {
	const ClothMethod *methods;
	const ClothState  *states;
	const ClothState  *initial;
} ClothDispatch;

CLOTH_RT_API(void, clothRtObjectResource, object_resource, const uint64_t handle, const ClothResourceOperation operation, void *argument,
             const ClothDispose dispose);
CLOTH_RT_API(uint64_t, clothRtObjectCreate, object_create, size_t bytes, size_t alignment, const void *const *types, ClothDestructor destroy,
             ClothDispose dispose);
CLOTH_RT_API(uint64_t, clothRtNewIdentity, new_identity, void);
CLOTH_RT_API(uint64_t, clothRtHeapCreate, heap_create, size_t bytes, size_t alignment, ClothDispose dispose);
CLOTH_RT_API(void, clothRtHeapRelease, heap_release, uint64_t *owner);
CLOTH_RT_API(void *, clothRtObjectData, object_data, uint64_t handle, uint8_t directSelf);
CLOTH_RT_API(void, clothRtObjectCheckBorrow, object_check_borrow, uint64_t owner, uint8_t access);
CLOTH_RT_API(void *, clothRtObjectBacking, object_backing, uint64_t handle, size_t bytes, size_t alignment);
CLOTH_RT_API(uint8_t, clothRtObjectIs, object_is, uint64_t handle, const void *type, uint8_t directSelf);
// Older objects borrow these results for the lifetime of the process.
CLOTH_RT_API(uint64_t, clothRtNumberBox, number_box, const ClothNumberType *type, const void *value, uint8_t present);
CLOTH_RT_API(uint64_t, clothRtNumberBoxOrdered, number_box_ordered, const ClothOrderedNumberType *type, const void *value, uint8_t present);
CLOTH_RT_API(uint64_t, clothRtNumberConstrain, number_constrain, uint64_t value, const void *tag, uint64_t lower, uint64_t upper, uint8_t inclusive);
// Owned constructors borrow their inputs and return one reference. Copies
// retain boxes only. Inline ints and class handles keep their usual lifetime.
CLOTH_RT_API(uint64_t, clothRtNumberBoxOwned, number_box_owned, const ClothOrderedNumberType *type, const void *value, uint8_t present);
CLOTH_RT_API(uint64_t, clothRtNumberConstrainOwned, number_constrain_owned, uint64_t value, const void *tag, uint64_t lower, uint64_t upper, uint8_t inclusive);
CLOTH_RT_API(void, clothRtNumberRetain, number_retain, uint64_t handle);
CLOTH_RT_API(void, clothRtNumberDrop, number_drop, uint64_t handle);
CLOTH_RT_API(uint8_t, clothRtNumberOrdered, number_ordered, uint64_t left, uint64_t right, uint8_t inclusive);
CLOTH_RT_API(uint8_t, clothRtNumberIs, number_is, uint64_t value, const void *type, uint8_t matchesInt, uint8_t directSelf);
CLOTH_RT_API(uint8_t, clothRtNumberEqual, number_equal, uint64_t left, uint64_t right, uint8_t leftSelf, uint8_t rightSelf);
CLOTH_RT_API(void, clothRtObjectRetain, object_retain, uint64_t handle);
CLOTH_RT_API(void, clothRtObjectDrop, object_drop, uint64_t handle);
CLOTH_RT_API(void, clothRtObjectBind, object_bind, uint64_t *owner, uint64_t handle, uint8_t fresh);
CLOTH_RT_API(void, clothRtObjectTemporary, object_temporary, const uint64_t *owner, uint8_t temporary);
CLOTH_RT_API(void, clothRtObjectField, object_field, uint64_t parent, uint64_t *owner, uint64_t handle);
CLOTH_RT_API(void, clothRtObjectMember, object_member, const uint64_t *address, void *context);
CLOTH_RT_API(void, clothRtObjectMembers, object_members, void *storage, ClothMembers visit, uint8_t action, uint64_t *pending, uint64_t parent, uint8_t access);
CLOTH_RT_API(void, clothRtObjectFinish, object_finish, uint64_t *pending, uint8_t transfer);
CLOTH_RT_API(void, clothRtObjectShift, object_shift, void *array, ClothMembers visit, uintptr_t old, size_t index, size_t stride, void *removed,
             uint64_t parent, uint8_t access);
CLOTH_RT_API(void, clothRtObjectTransfer, object_transfer, uint64_t *owner, uint64_t handle, uint64_t *destination);
CLOTH_RT_API(void, clothRtObjectMove, object_move, uint64_t *owner, uint64_t handle, uint64_t *destination);
CLOTH_RT_API(void, clothRtObjectPass, object_pass, uint64_t *owner, uint64_t handle, uint32_t index);
CLOTH_RT_API(void, clothRtObjectParameter, object_parameter, uint64_t *owner, uint64_t handle, uint32_t index);
CLOTH_RT_API(void, clothRtObjectMoveMember, object_move_member, uint64_t *owner, uint64_t handle, uint64_t replacement, uint64_t *destination);
CLOTH_RT_API(void, clothRtObjectCleanup, object_cleanup, uint64_t *owner, uint8_t detachOnly);
CLOTH_RT_API(void, clothRtObjectStoreBorrow, object_store_borrow, uint64_t owner, uint8_t access, uint64_t handle);
CLOTH_RT_API(void, clothRtObjectDelete, object_delete, uint64_t handle, uint64_t authority);
CLOTH_RT_API(void, clothRtObjectAcquire, object_acquire, uint64_t owner, uint64_t child);
CLOTH_RT_API(void, clothRtObjectRelease, object_release, uint64_t owner, uint64_t child);
CLOTH_RT_API(void, clothRtObjectCheckMutation, object_check_mutation, uint64_t owner);
CLOTH_RT_API(void, clothRtObjectSetCleanup, object_set_cleanup, uint64_t owner, uint8_t active);
CLOTH_RT_API(void, clothRtObjectConfigure, object_configure, uint64_t self, const ClothDispatch *dispatch);
CLOTH_RT_API(ClothMethod, clothRtObjectMethod, object_method, uint64_t self, size_t index, uint8_t directSelf);
CLOTH_RT_API(ClothMethod, clothRtNumberStateMethod, number_state_method, uint64_t self, size_t index, uint8_t directSelf, const void *tag,
             ClothMethod boxedMethod);
CLOTH_RT_API(uint8_t, clothRtObjectBeginInitial, object_begin_initial, uint64_t self, const void *concreteType);
// Compatibility query for the most recently entered state that is still active.
CLOTH_RT_API(const void *, clothRtObjectState, object_state, uint64_t self, uint8_t directSelf);
CLOTH_RT_API(uint8_t, clothRtObjectHasState, object_has_state, uint64_t self, const void *tag, uint8_t directSelf);
CLOTH_RT_API(void, clothRtObjectLeave, object_leave, uint64_t self, const void *tag);
CLOTH_RT_API(void *, clothRtObjectEnter, object_enter, uint64_t self, const void *tag, size_t bytes, size_t alignment, ClothDispose dispose);
CLOTH_RT_API(void *, clothRtObjectPayload, object_payload, uint64_t self, const void *tag);

#ifdef __cplusplus
}
#endif

#endif
