// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/objects/Ownership.rst
// See Documentation/language/objects/States.rst
// See Documentation/compiler/internals/Backend.rst

#include "runtime_internal.h"
#include <cloth/array.h>
#include <cloth/object.h>
#include <runtime.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Backing {
	struct Backing *next;
	void           *data;
	size_t          bytes;
};

struct Activation {
	struct Activation *next;
	const ClothState  *state;
	struct Backing    *block;
	void              *payload;
	ClothDispose       dispose;
	uint8_t            entered;
};

enum Lifetime { Vacant, Live, Destroying, BoxedNumber, ConstrainedNumber };

// The index borrows the boxes. A link points into a bucket or another
// stable allocation, never into the resizable slot table.
struct NumberEntry {
	struct NumberEntry *next, **link;
	uint64_t            handle;
};

struct NumberBox {
	struct NumberEntry     entry;
	const ClothNumberType *type;
	ClothNumberLess        less;
	unsigned char         *value;
};

// The state body reads this payload using the standard library NumberBounds layout.
struct NumberBounds {
	uint64_t lower, upper;
	uint8_t  upperInclusive;
};

struct ConstrainedBox {
	struct NumberEntry  entry;
	uint64_t            value;
	ClothState          active;
	struct NumberBounds bounds;
	struct Activation   activation;
};

// Small, stable cells cover two operands with independent bounds. Only a
// live slot reserves a cell. Wider values and additional live boxes use
// the ordinary backing allocator. All access to the free cells is locked.
static struct {
	struct NumberBox box;
	unsigned char    bytes[16];
} smallNumbers[8];
static struct ConstrainedBox smallConstraints[4];

// Ordinary object handles have a nonzero generation and a nonzero slot.
// The 2^32 handles from 1 through 2^32 encode every signed int without allocating.
static const uint64_t      LAST_INLINE_INT = UINT64_C(1) << 32;
static struct NumberEntry *numberBuckets[1021];
static struct NumberEntry *constraintBuckets[1021];

// A binding identifies an owning local, class field or aggregate cell.
// A list has a parent handle without a binding.
struct ObjectSlot {
	uint32_t generation;

	union {
		uint32_t nextFree, nextPending, argument;
	};
	uint32_t             previousPending;
	uint32_t             result;
	uint8_t              state; // enum Lifetime
	uint8_t              temporary;
	uint8_t              cleaning;
	uint8_t              resourceTag;
	size_t               references;
	size_t               position;
	uint64_t             owner;
	const uint64_t      *binding;
	uint64_t            *pending;
	uint64_t            *returnMark;
	void                *storage;
	struct Backing      *blocks;
	const void *const   *types;
	ClothDestructor      destroy;
	ClothObjectGuard     guard;
	size_t               changes;
	ClothDispose         dispose;
	void                *resource;
	ClothDispose         disposeResource;
	const ClothDispatch *dispatch;
	struct Activation   *active;
};

static struct ObjectSlot *slots;
static size_t             count, capacity;
static uint32_t           freeHead;
// This lock protects registry metadata. object_data returns storage after
// unlocking, so it is not an access guard for concurrent Cloth code.
static atomic_flag        registryLock = ATOMIC_FLAG_INIT;

static void lockRegistry (void) {
	while (atomic_flag_test_and_set_explicit(&registryLock, memory_order_acquire)) {
	}
}

static void unlockRegistry (void) {
	atomic_flag_clear_explicit(&registryLock, memory_order_release);
}

static _Noreturn void failLocked (const char *reason) {
	unlockRegistry();
	fflush(stdout);
	fprintf(stderr, "Cloth runtime error: %s\n", reason);
	exit(1);
}

static struct Activation **activationLink (struct ObjectSlot *slot, const void *tag) {
	struct Activation **link = &slot->active;
	while (*link && (*link)->state->tag != tag) link = &(*link)->next;
	return link;
}

static struct Activation *activate (struct ObjectSlot *slot, const ClothState *state) {
	struct Activation **link  = activationLink(slot, state->tag);
	struct Activation  *entry = *link;
	if (entry) {
		*link = entry->next;
	} else {
		entry = calloc(1, sizeof(*entry));
		if (!entry) failLocked("unable to allocate object state");
		entry->state = state;
	}
	entry->next  = slot->active;
	slot->active = entry;
	return entry;
}

static void freePayload (struct Activation *entry) {
	if (entry->dispose && entry->payload) entry->dispose(entry->payload);
	free(entry->block);
	entry->block   = NULL;
	entry->payload = NULL;
	entry->dispose = NULL;
}

static void removeActivation (struct Activation **link) {
	struct Activation *entry = *link;
	*link                    = entry->next;
	freePayload(entry);
	free(entry);
}

static void freeStorage (struct ObjectSlot *slot) {
	if (slot->resource) slot->disposeResource(slot->resource);
	// A constrained primitive's only state is embedded in its box.
	if (slot->state == ConstrainedNumber) slot->active = NULL;
	while (slot->active) removeActivation(&slot->active);
	if (slot->dispose && slot->storage) slot->dispose(slot->storage);
	while (slot->blocks) {
		struct Backing *block = slot->blocks;
		slot->blocks          = block->next;
		free(block);
	}
}

static void shutdownRegistry (void) {
	// Detach any remaining cycles. Disposing their fields must not run
	// user destructors or reclaim another slot in this sweep.
	const size_t length = count;
	count = 0;
	for (size_t i = 0; i < length; ++i) freeStorage(&slots[i]);
	free(slots);
	memset(numberBuckets, 0, sizeof(numberBuckets));
	memset(constraintBuckets, 0, sizeof(constraintBuckets));
	slots = NULL;
	count = capacity = 0;
	freeHead         = 0;
}

static struct ObjectSlot *matchingSlot (const uint64_t handle) {
	const uint32_t     index = (uint32_t)handle;
	struct ObjectSlot *slot  = index && index <= count ? &slots[index - 1] : NULL;
	return slot && slot->generation == (uint32_t)(handle >> 32) && slot->state != Vacant ? slot : NULL;
}

static struct ObjectSlot *lookup (const uint64_t handle, const int access) {
	struct ObjectSlot *slot = matchingSlot(handle);
	if (!slot)
		failLocked(access == ClothBorrowHeapCell ? "access to a released heap allocation" : "access to a deleted class instance");
	if (slot->state == Destroying && access != ClothBorrowDirectSelf) failLocked("access to a class instance during destruction");
	return slot;
}

static struct ObjectSlot *lockResource (uint64_t handle, ClothDispose dispose) {
	lockRegistry();
	struct ObjectSlot *slot = lookup(handle, 0);
	if (slot->resource && slot->disposeResource != dispose) failLocked("incompatible class resource");
	slot->disposeResource = dispose;
	return slot;
}

void clothRtObjectResource (const uint64_t handle, const ClothResourceOperation operation, void *argument, const ClothDispose dispose) {
	struct ObjectSlot *slot = lockResource(handle, dispose);
	operation(&slot->resource, argument);
	unlockRegistry();
}

void clothTaggedResource (uint64_t handle, ClothTaggedOperation operation, void *argument, ClothDispose dispose) {
	struct ObjectSlot *slot = lockResource(handle, dispose);
	operation(&slot->resource, &slot->resourceTag, argument);
	if (!slot->resource) slot->resourceTag = 0;
	unlockRegistry();
}

static void *allocateBlock (struct Backing **blocks, size_t bytes, const size_t alignment) {
	if (!bytes) bytes = 1;
	// The payload and its alignment padding must remain within the range
	// that C pointer subtraction and LLVM field offsets can address.
	if (!alignment || alignment & alignment - 1 || alignment - 1 > (size_t)PTRDIFF_MAX - sizeof(struct Backing) ||
	    bytes > (size_t)PTRDIFF_MAX - sizeof(struct Backing) - (alignment - 1))
		failLocked("class storage exceeds addressable memory");
	struct Backing *block = calloc(1, sizeof(*block) + bytes + alignment - 1);
	if (!block) failLocked("unable to allocate class storage");
	block->next           = *blocks;
	*blocks               = block;
	const uintptr_t start = (uintptr_t)(block + 1);
	block->data           = (unsigned char *)(block + 1) + (-start & alignment - 1);
	block->bytes          = bytes;
	return block->data;
}

static uint32_t reserveSlot (void) {
	if (freeHead) {
		const uint32_t index = freeHead;
		freeHead             = slots[index - 1].nextFree;
		return index;
	}
	const size_t limit = (size_t)PTRDIFF_MAX / sizeof(*slots) < UINT32_MAX ? (size_t)PTRDIFF_MAX / sizeof(*slots) : UINT32_MAX;
	if (count == limit) failLocked("object identity space exhausted");
	if (count == capacity) {
		const size_t       next  = !capacity ? 16 : capacity > limit / 2 ? limit : capacity * 2;
		struct ObjectSlot *grown = realloc(slots, next * sizeof(*slots));
		if (!grown) failLocked("unable to allocate class storage");
		slots    = grown;
		capacity = next;
		if (!count && atexit(shutdownRegistry)) failLocked("unable to register class storage cleanup");
	}
	slots[count] = (struct ObjectSlot){ .generation = 1 };
	return (uint32_t)++count;
}

uint64_t clothRtObjectCreate (const size_t bytes, const size_t alignment, const void *const *types, const ClothDestructor destroy, const ClothDispose dispose) {
	lockRegistry();
	const uint32_t     index = reserveSlot();
	struct ObjectSlot *slot  = &slots[index - 1];
	slot->state              = Live;
	slot->references         = 1;
	slot->types              = types;
	slot->destroy            = destroy;
	slot->dispose            = dispose;
	slot->storage            = allocateBlock(&slot->blocks, bytes, alignment);
	const uint64_t handle    = ((uint64_t)slot->generation << 32) | index;
	unlockRegistry();
	return handle;
}

uint64_t clothRtNewIdentity (void) {
	return clothRtObjectCreate(0, 1, NULL, NULL, NULL);
}

uint64_t clothRtHeapCreate (size_t bytes, size_t alignment, ClothDispose dispose) {
	return clothRtObjectCreate(bytes, alignment, NULL, NULL, dispose);
}

void clothRtHeapRelease (uint64_t *owner) {
	const uint64_t cell = *owner;
	*owner              = 0;
	clothRtObjectDelete(cell, 0);
}

// Attach only after the entire constructor chain completes. The guard
// reads fields and membership, so never invoke it under the registry lock.
void clothRtObjectGuard (const uint64_t self, const ClothObjectGuard check, const ClothDiagnosticSite *site) {
	lockRegistry();
	lookup(self, 0)->guard = check;
	unlockRegistry();
	check(self, site);
}

void clothRtObjectBeginChange (const uint64_t self) {
	lockRegistry();
	++lookup(self, 0)->changes;
	unlockRegistry();
}

static void checkObject (const uint64_t self, const ClothDiagnosticSite *site, const int finish) {
	lockRegistry();
	struct ObjectSlot *slot = lookup(self, ClothBorrowDirectSelf);
	if (finish) --slot->changes;
	const ClothObjectGuard check = slot->state == Live && !slot->changes ? slot->guard : NULL;
	unlockRegistry();
	if (check) check(self, site);
}

void clothRtObjectEndChange (const uint64_t self, const ClothDiagnosticSite *site) {
	checkObject(self, site, 1);
}

static int sharesOwner (const ClothInvariant *item, const ClothInvariant *const *others, size_t count) {
	for (size_t i = 0; i < count; ++i)
		for (const ClothInvariant *other = others[i]; other; other = other->outer)
			if (other->storage == item->storage && other->check == item->check && other->object == item->object) return 1;
	return 0;
}

// Multiple assignment commits all writes first. A shared owner heads the
// same outer chain, so leave that whole suffix to its last occurrence.
// This checks each affected value once, after all its affected children.
void clothRtCheckInvariants (const ClothInvariant *const *owners, const size_t length, const ClothDiagnosticSite *site) {
	for (size_t i = 0; i < length; ++i) {
		for (const ClothInvariant *item = owners[i]; item; item = item->outer) {
			if (sharesOwner(item, owners + i + 1, length - i - 1)) break;
			if (item->check)
				item->check(item->storage, site);
			else
				checkObject(item->object, site, 0);
		}
	}
}

void *clothRtObjectData (const uint64_t handle, const uint8_t directSelf) {
	lockRegistry();
	void *storage = lookup(handle, directSelf)->storage;
	unlockRegistry();
	return storage;
}

void clothRtObjectCheckBorrow (const uint64_t owner, uint8_t access) {
	access &= ~ClothBorrowMember;
	if (access == ClothBorrowLocal) return;
	if (access == ClothBorrowArrayReceiver) {
		const ClothArrayReceiverBorrow *borrow = (const ClothArrayReceiverBorrow *)(uintptr_t)owner;
		clothRtObjectCheckBorrow(borrow->owner, borrow->access);
		// The array runtime supplies its validator only for programs that borrow these receivers.
		borrow->check(borrow->buffer, borrow->generation);
	} else if (access == ClothBorrowObjectField || access == ClothBorrowSelfField) {
		(void)clothRtObjectData(owner, access == ClothBorrowSelfField);
	} else if (owner) {
		(void)clothRtObjectData(owner, access);
	}
}

void *clothRtObjectBacking (const uint64_t handle, const size_t bytes, const size_t alignment) {
	lockRegistry();
	void *storage = allocateBlock(&lookup(handle, 0)->blocks, bytes, alignment);
	unlockRegistry();
	return storage;
}

static uint8_t hasType (const void *const *view, const void *type) {
	while (view && *view && *view != type) ++view;
	return view && *view;
}

uint8_t clothRtObjectIs (const uint64_t handle, const void *type, const uint8_t directSelf) {
	if (!handle) return 0;
	lockRegistry();
	const uint8_t found = hasType(lookup(handle, directSelf)->types, type);
	unlockRegistry();
	return found;
}

static void recycleSlot (uint64_t handle, struct ObjectSlot *slot) {
	const uint32_t generation = slot->generation;
	*slot                     = (struct ObjectSlot){ .generation = generation };
	if (generation != UINT32_MAX) {
		++slot->generation;
		slot->nextFree = freeHead;
		freeHead       = (uint32_t)handle;
	}
}

static void linkNumber (struct NumberEntry **bucket, struct NumberEntry *entry, uint64_t handle, int owned) {
	*entry = (struct NumberEntry){ .next = *bucket, .link = bucket, .handle = handle };
	if (entry->next) entry->next->link = &entry->next;
	*bucket                 = entry;
	struct ObjectSlot *slot = matchingSlot(handle);
	slot->storage           = entry;
	slot->references        = owned;
}

// Zero references marks a legacy box. A legacy caller can also look up
// an existing owned box and keep the handle indefinitely.
static void retainNumber (uint64_t handle, int owned) {
	if (handle <= LAST_INLINE_INT) return;
	struct ObjectSlot *slot = matchingSlot(handle);
	if (!slot || (slot->state != BoxedNumber && slot->state != ConstrainedNumber) || !slot->references) return;
	if (!owned) {
		slot->references = 0;
		return;
	}
	if (slot->references == SIZE_MAX) failLocked("too many numeric references");
	++slot->references;
}

void clothRtNumberRetain (uint64_t handle) {
	if (handle <= LAST_INLINE_INT) return;
	lockRegistry();
	retainNumber(handle, 1);
	unlockRegistry();
}

void clothRtNumberDrop (uint64_t handle) {
	if (handle <= LAST_INLINE_INT) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (!slot || (slot->state != BoxedNumber && slot->state != ConstrainedNumber) || !slot->references || --slot->references) {
		unlockRegistry();
		return;
	}
	struct NumberEntry *entry = slot->storage;
	*entry->link              = entry->next;
	if (entry->next) entry->next->link = entry->link;
	// Copy the handles before publishing the free cell. Another call
	// can reuse its storage as soon as we release the lock.
	uint64_t            value  = 0;
	struct NumberBounds bounds = { 0 };
	if (slot->state == ConstrainedNumber) {
		const struct ConstrainedBox *box = slot->storage;
		value                            = box->value;
		bounds                           = box->bounds;
	}
	*entry                    = (struct NumberEntry){ 0 };
	struct ObjectSlot retired = *slot;
	recycleSlot(handle, slot);
	unlockRegistry();

	if (retired.state == ConstrainedNumber) {
		clothRtNumberDrop(value);
		clothRtNumberDrop(bounds.lower);
		clothRtNumberDrop(bounds.upper);
	}
	freeStorage(&retired);
}

static struct NumberBox *numberStorage (struct ObjectSlot *slot, size_t bytes) {
	if (bytes <= sizeof(smallNumbers[0].bytes)) {
		for (size_t i = 0; i < sizeof(smallNumbers) / sizeof(*smallNumbers); ++i) {
			if (smallNumbers[i].box.entry.handle) continue;
			smallNumbers[i].box.value = smallNumbers[i].bytes;
			return &smallNumbers[i].box;
		}
	}
	struct NumberBox *box = allocateBlock(&slot->blocks, sizeof(*box) + bytes, _Alignof(struct NumberBox));
	box->value            = (unsigned char *)(box + 1);
	return box;
}

static struct ConstrainedBox *constraintStorage (struct ObjectSlot *slot) {
	for (size_t i = 0; i < sizeof(smallConstraints) / sizeof(*smallConstraints); ++i)
		if (!smallConstraints[i].entry.handle) return &smallConstraints[i];
	return allocateBlock(&slot->blocks, sizeof(struct ConstrainedBox), _Alignof(struct ConstrainedBox));
}

static uint64_t boxNumber (const ClothNumberType *type, ClothNumberLess less, const void *value, uint8_t present, int owned) {
	if (!present) return 0;
	lockRegistry();
	if (type->bytes > (size_t)PTRDIFF_MAX - sizeof(struct NumberBox)) failLocked("numeric value exceeds addressable memory");
	const unsigned char *bytes = value;
	uint32_t             hash  = (uint32_t)(uintptr_t)type->views[0];
	for (size_t i = 0; i < type->bytes; ++i) hash = (hash ^ bytes[i]) * UINT32_C(16777619);
	struct NumberEntry **bucket = &numberBuckets[hash % (sizeof(numberBuckets) / sizeof(*numberBuckets))];
	for (const struct NumberEntry *entry = *bucket; entry; entry = entry->next) {
		const struct NumberBox *box = (const struct NumberBox *)entry;
		if (box->type == type && !memcmp(box->value, value, type->bytes)) {
			const uint64_t handle = entry->handle;
			retainNumber(handle, owned);
			unlockRegistry();
			return handle;
		}
	}
	const uint32_t     index  = reserveSlot();
	struct ObjectSlot *slot   = &slots[index - 1];
	struct NumberBox  *box    = numberStorage(slot, type->bytes);
	const uint64_t     handle = ((uint64_t)slot->generation << 32) | index;
	box->type                 = type;
	box->less                 = less;
	memcpy(box->value, value, type->bytes);
	slot->state = BoxedNumber;
	slot->types = type->views;
	linkNumber(bucket, &box->entry, handle, owned);
	unlockRegistry();
	return handle;
}

uint64_t clothRtNumberBox (const ClothNumberType *type, const void *value, const uint8_t present) {
	return boxNumber(type, NULL, value, present, 0);
}

uint64_t clothRtNumberBoxOrdered (const ClothOrderedNumberType *type, const void *value, const uint8_t present) {
	return boxNumber(&type->type, type->less, value, present, 0);
}

uint64_t clothRtNumberBoxOwned (const ClothOrderedNumberType *type, const void *value, uint8_t present) {
	return boxNumber(&type->type, type->less, value, present, 1);
}

static uint64_t constrainNumber (uint64_t value, const void *tag, uint64_t lower, uint64_t upper, uint8_t inclusive, int owned) {
	if (!value) return 0;
	lockRegistry();
	const uint64_t       hash   = (value * 31 + lower) * 31 + upper;
	struct NumberEntry **bucket = &constraintBuckets[hash % (sizeof(constraintBuckets) / sizeof(*constraintBuckets))];
	for (const struct NumberEntry *entry = *bucket; entry; entry = entry->next) {
		const struct ConstrainedBox *box = (const struct ConstrainedBox *)entry;
		if (box->value == value && box->active.tag == tag && box->bounds.lower == lower && box->bounds.upper == upper &&
		    box->bounds.upperInclusive == inclusive) {
			const uint64_t handle = entry->handle;
			retainNumber(handle, owned);
			unlockRegistry();
			return handle;
		}
	}
	const uint32_t         index  = reserveSlot();
	struct ObjectSlot     *slot   = &slots[index - 1];
	struct ConstrainedBox *box    = constraintStorage(slot);
	const uint64_t         handle = ((uint64_t)slot->generation << 32) | index;
	*box                          = (struct ConstrainedBox){ .value = value, .active = { .tag = tag }, .bounds = { lower, upper, inclusive } };
	// A bounds snapshot owns these three references once, even if several
	// handles share the snapshot or its endpoints coincide.
	retainNumber(value, 1);
	retainNumber(lower, 1);
	retainNumber(upper, 1);
	slot->state = ConstrainedNumber;
	linkNumber(bucket, &box->entry, handle, owned);
	box->activation = (struct Activation){ .state = &box->active, .payload = &box->bounds, .entered = 1 };
	slot->active    = &box->activation;
	unlockRegistry();
	return handle;
}

uint64_t clothRtNumberConstrain (uint64_t value, const void *tag, uint64_t lower, uint64_t upper, uint8_t inclusive) {
	return constrainNumber(value, tag, lower, upper, inclusive, 0);
}

uint64_t clothRtNumberConstrainOwned (uint64_t value, const void *tag, uint64_t lower, uint64_t upper, uint8_t inclusive) {
	return constrainNumber(value, tag, lower, upper, inclusive, 1);
}

struct NumberValue {
	uint64_t                handle;
	const struct NumberBox *box;
	const void *const      *types;
};

// Read under the registry lock. The box and type descriptor remain valid after the slot table moves.
static struct NumberValue numberValue (uint64_t handle, const uint8_t directSelf) {
	const struct ObjectSlot *slot = handle > LAST_INLINE_INT ? lookup(handle, directSelf) : NULL;
	if (slot && slot->state == ConstrainedNumber) {
		handle = ((const struct ConstrainedBox *)slot->storage)->value;
		slot   = handle > LAST_INLINE_INT ? lookup(handle, directSelf) : NULL;
	}
	return (struct NumberValue){ .handle = handle, .box = slot && slot->state == BoxedNumber ? slot->storage : NULL, .types = slot ? slot->types : NULL };
}

static uint8_t equalNumbers (struct NumberValue a, struct NumberValue b) {
	if (a.box && b.box && a.box->type == b.box->type && a.box->type->equal) return a.box->type->equal(a.box->value, b.box->value);
	return a.handle == b.handle;
}

uint8_t clothRtNumberIs (const uint64_t value, const void *type, const uint8_t matchesInt, const uint8_t directSelf) {
	if (value <= LAST_INLINE_INT) return value && matchesInt;
	lockRegistry();
	const struct NumberValue raw   = numberValue(value, directSelf);
	const uint8_t            found = raw.handle <= LAST_INLINE_INT ? matchesInt : hasType(raw.types, type);
	unlockRegistry();
	return found;
}

uint8_t clothRtNumberEqual (const uint64_t left, const uint64_t right, const uint8_t leftSelf, const uint8_t rightSelf) {
	if (!left || !right || (left <= LAST_INLINE_INT && right <= LAST_INLINE_INT)) return left == right;
	lockRegistry();
	const struct NumberValue a = numberValue(left, leftSelf), b = numberValue(right, rightSelf);
	unlockRegistry();
	// Floating equality handles signed zeros and NaNs. Interned integer handles already compare by exact type and value.
	return equalNumbers(a, b);
}

uint8_t clothRtNumberOrdered (uint64_t left, uint64_t right, const uint8_t inclusive) {
	if (left > LAST_INLINE_INT || right > LAST_INLINE_INT) {
		lockRegistry();
		const struct NumberValue a = numberValue(left, 0), b = numberValue(right, 0);
		unlockRegistry();
		left  = a.handle;
		right = b.handle;
		if (left > LAST_INLINE_INT || right > LAST_INLINE_INT) {
			if (!a.box || !b.box || a.box->type != b.box->type || !a.box->less) return 0;
			return a.box->less(a.box->value, b.box->value) || (inclusive && equalNumbers(a, b));
		}
	}
	if (!left || !right) return 0;
	const uint32_t a = (uint32_t)(left - 1) ^ UINT32_C(0x80000000), b = (uint32_t)(right - 1) ^ UINT32_C(0x80000000);
	return inclusive ? a <= b : a < b;
}

// A replacement can displace several objects. Keep them linked by index
// until the new value is installed. A destructor can explicitly delete or
// transfer another pending child, even if the registry moves in between.
// An offered slot joins the pending list only when the result contains
// its handle. Until then its original binding still owns it.
static void unlinkPending (struct ObjectSlot *slot) {
	if (!slot->pending) return;
	if (slot->binding == slot->pending) {
		if (slot->previousPending)
			slots[slot->previousPending - 1].nextPending = slot->nextPending;
		else
			*slot->pending = slot->nextPending;
		if (slot->nextPending) slots[slot->nextPending - 1].previousPending = slot->previousPending;
		slot->previousPending = slot->nextPending = 0;
	}
	slot->pending = NULL;
}

static void enqueue (struct ObjectSlot *slot, uint64_t *pending, uint32_t index) {
	unlinkPending(slot);
	slot->binding     = pending;
	slot->pending     = pending;
	slot->owner       = 0;
	slot->temporary   = 0;
	slot->nextPending = (uint32_t)*pending;
	if (slot->nextPending) slots[slot->nextPending - 1].previousPending = index;
	*pending = index;
}

// Both the destructor and field disposal can destroy other objects and
// relocate the registry. Never hold the lock across either callback.
static void destroyLocked (const uint64_t handle, struct ObjectSlot *slot) {
	unlinkPending(slot);
	slot->owner                   = 0;
	slot->binding                 = NULL;
	slot->state                   = Destroying;
	const ClothDestructor destroy = slot->destroy;
	unlockRegistry();
	if (destroy) destroy(handle);
	lockRegistry();
	slot = lookup(handle, 1);
	struct ObjectSlot retired = *slot;
	recycleSlot(handle, slot);
	unlockRegistry();
	freeStorage(&retired);
}

// Explicit deletion invalidates every alias. Copying or cleaning up a
// stale handle must leave a later occupant of the slot alone.
void clothRtObjectRetain (const uint64_t handle) {
	if (handle <= LAST_INLINE_INT) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (slot && slot->state == Live) {
		if (slot->references == SIZE_MAX) failLocked("too many class references");
		++slot->references;
	}
	unlockRegistry();
}

void clothRtObjectDrop (const uint64_t handle) {
	if (handle <= LAST_INLINE_INT) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (slot && slot->state == Live && !--slot->references && !slot->owner) {
		destroyLocked(handle, slot);
		return;
	}
	unlockRegistry();
}

// A cleanup slot's address identifies its owner. The registry never
// dereferences it. A returned owner stays in transit until the receiving
// expression takes it, without changing the ABI of ordinary handles.
static const uint64_t inTransit;
static const uint64_t inArgument;
static const uint64_t inAggregate;

static void detachBinding (struct ObjectSlot *slot) {
	unlinkPending(slot);
	slot->binding   = NULL;
	slot->result    = 0;
	slot->temporary = 0;
}

void clothRtObjectCleanup (uint64_t *owner, const uint8_t detachOnly) {
	const uint64_t handle = *owner;
	if (!handle) return;
	*owner = 0;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (slot && slot->state == Live && slot->binding == owner) {
		// Older compilers requested a detach for every temporary.
		if (!detachOnly) {
			destroyLocked(handle, slot);
			return;
		}
		detachBinding(slot);
	}
	unlockRegistry();
}

void clothRtObjectBind (uint64_t *owner, const uint64_t handle, const uint8_t fresh) {
	if (*owner != handle) clothRtObjectCleanup(owner, 0);
	if (handle <= LAST_INLINE_INT) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (slot && slot->state == Live && !slot->owner && !slot->result && (slot->binding == &inTransit || (fresh && !slot->binding))) {
		slot->binding   = owner;
		slot->position  = 0;
		slot->temporary = 1;
		*owner          = handle;
	}
	unlockRegistry();
}

void clothRtObjectTemporary (const uint64_t *owner, const uint8_t temporary) {
	if (!*owner) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(*owner);
	if (slot && slot->state == Live && slot->binding == owner && !slot->owner) slot->temporary = temporary;
	unlockRegistry();
}

void clothRtObjectTransfer (uint64_t *owner, const uint64_t handle, uint64_t *destination) {
	if (!handle || *owner != handle) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (slot && slot->binding == owner && slot->result) {
		unlockRegistry();
		return;
	}
	*owner = 0;
	if (slot && slot->state == Live && slot->binding == owner) {
		unlinkPending(slot);
		if (destination) *destination = handle;
		slot->binding   = destination ? destination : &inTransit;
		slot->temporary = 0;
	}
	unlockRegistry();
}

static void moveToTemporary (struct ObjectSlot *slot, const uint64_t handle, uint64_t *destination) {
	unlinkPending(slot);
	*destination    = handle;
	slot->owner     = 0;
	slot->binding   = destination;
	slot->position  = 0;
	slot->temporary = 1;
}

// Unlike an implicit transfer, an explicit move requires this exact
// binding to own the live handle, even after a call or a borrowed write.
void clothRtObjectMove (uint64_t *owner, const uint64_t handle, uint64_t *destination) {
	lockRegistry();
	struct ObjectSlot *slot = handle > LAST_INLINE_INT ? lookup(handle, 0) : NULL;
	if (!slot || !owner || *owner != handle || slot->binding != owner || slot->owner)
		failLocked("move requires a local that owns the class instance");
	*owner = 0;
	moveToTemporary(slot, handle, destination);
	unlockRegistry();
}

// Stage temporary owners only when dispatch is committed. An expression
// that returned an alias or null has an empty slot. The index distinguishes
// the owning parameter from other arguments with the same handle.
void clothRtObjectPass (uint64_t *owner, const uint64_t handle, const uint32_t index) {
	if (owner && !*owner) return;
	lockRegistry();
	struct ObjectSlot *slot = lookup(handle, 0);
	if (!owner || *owner != handle || slot->binding != owner || !slot->temporary || slot->owner)
		failLocked("argument no longer owns the class instance");
	unlinkPending(slot);
	*owner          = 0;
	slot->binding   = &inArgument;
	slot->argument  = index;
	slot->temporary = 0;
	unlockRegistry();
}

void clothRtObjectParameter (uint64_t *owner, const uint64_t handle, const uint32_t index) {
	if (handle <= LAST_INLINE_INT) return;
	lockRegistry();
	struct ObjectSlot *slot = matchingSlot(handle);
	if (slot && slot->state == Live && slot->binding == &inArgument && slot->argument == index) {
		slot->argument = 0;
		slot->binding  = owner;
		*owner         = handle;
	}
	unlockRegistry();
}

static void checkOwnershipCycle (const uint64_t owner, const uint64_t child, const char *reason) {
	for (uint64_t ancestor = owner; ancestor; ancestor = lookup(ancestor, ClothBorrowDirectSelf)->owner) {
		if (ancestor == child) failLocked(reason);
	}
}

// A member's binding address identifies the exact owner, even when two
// fields or a copied array contain identical handles. Validate both sides
// before detaching either. No destructor runs during the exchange.
void clothRtObjectMoveMember (uint64_t *owner, const uint64_t handle, const uint64_t replacement, uint64_t *destination) {
	lockRegistry();
	if (!handle) failLocked("cannot move from an empty field or array element");
	struct ObjectSlot *slot = handle > LAST_INLINE_INT ? lookup(handle, 0) : NULL;
	if (!slot || slot->state != Live || slot->binding != owner || *owner != handle)
		failLocked("field or array element does not own the class instance");
	if (replacement) {
		struct ObjectSlot *next = replacement > LAST_INLINE_INT ? lookup(replacement, 0) : NULL;
		if (!next || next == slot || !next->temporary) failLocked("move replacement must supply an owned class instance");
		checkOwnershipCycle(slot->owner, replacement, "replacement would create an ownership cycle");
		unlinkPending(next);
		next->owner     = slot->owner;
		next->binding   = owner;
		next->temporary = 0;
	}
	*owner = replacement;
	moveToTemporary(slot, handle, destination);
	unlockRegistry();
}

struct MemberContext {
	uint64_t *pending;
	uint64_t  parent;
	size_t    position;
	uintptr_t base, old;
	size_t    stride;
	uint8_t   action;
	uint8_t   deferred, retry;
};

static uint64_t memberParent (uint64_t parent, uint8_t access) {
	access &= ~ClothBorrowMember;
	while (access == ClothBorrowArrayReceiver) {
		const ClothArrayReceiverBorrow *borrow = (const ClothArrayReceiverBorrow *)(uintptr_t)parent;
		parent                                 = borrow->owner;
		access                                 = borrow->access;
	}
	return parent;
}

// A whole value can contain an alias before the owning occurrence.
// Prefer the original position. A projection or a new aggregate can
// omit that position, in which case a second walk claims what remains.
static int preferLater (struct MemberContext *walk, const struct ObjectSlot *slot) {
	if (walk->retry || slot->position <= walk->position) return 0;
	walk->deferred = 1;
	return 1;
}

static int containsBinding (const struct Backing *block, const uint64_t *binding) {
	const uintptr_t base = (uintptr_t)block->data, address = (uintptr_t)binding;
	return address >= base && address - base < block->bytes;
}

static int storedInObject (const struct ObjectSlot *owner, const uint64_t *binding) {
	for (const struct Backing *block = owner->blocks; block; block = block->next)
		if (containsBinding(block, binding)) return 1;
	for (const struct Activation *entry = owner->active; entry; entry = entry->next)
		for (const struct Backing *block = entry->block; block; block = block->next)
			if (containsBinding(block, binding)) return 1;
	return 0;
}

// Returning a field of a local class can transfer its ownership when the
// parent is destroyed on this edge. The binding must live in the parent's
// storage or be the owning cell of a returned array. An individual collection
// entry in a separate array buffer stays a visitor.
// Mark all results first so a returned parent keeps ownership of its fields.
static int offeredClassAncestor (const struct ObjectSlot *slot, const uint64_t *result, uint64_t *pending, const int projection) {
	if (!slot->binding || slot->binding == pending) return 0;
	int direct = 1;
	for (uint64_t parent = slot->owner; parent;) {
		const struct ObjectSlot *ancestor = matchingSlot(parent);
		if (!ancestor || ancestor->state != Live ||
		    (slot->binding != result && !storedInObject(ancestor, slot->binding) && !(direct && projection)) ||
		    ancestor->returnMark == pending)
			return 0;
		if (ancestor->pending == pending && ancestor->binding != pending) return 1;
		if (!ancestor->binding) return 0;
		slot   = ancestor;
		result = NULL;
		direct = 0;
		parent = ancestor->owner;
	}
	return 0;
}

// Walkers only enumerate live handle addresses. They never call user code,
// so the whole walk can share one registry lock.
void clothRtObjectMember (const uint64_t *address, void *context) {
	struct MemberContext *walk = context;
	struct ObjectSlot    *slot = matchingSlot(*address);
	++walk->position;
	if (walk->action == ClothLocate) ++*walk->pending;
	if (!slot || slot->state != Live) return;
	if (walk->stride) {
		// Separate buffers of nested arrays do not move with their descriptor.
		const uintptr_t offset = (uintptr_t)address - walk->base;
		if (offset < walk->stride && (uintptr_t)slot->binding == walk->old + offset) slot->binding = address;
		return;
	}
	switch (walk->action) {
		case ClothCollect:
			if (slot->binding == address) {
				slot->position = walk->position;
				enqueue(slot, walk->pending, (uint32_t)*address);
			}
			break;
		case ClothInstall:
			if (slot->temporary || (walk->pending && slot->binding == walk->pending)) {
				if (preferLater(walk, slot)) break;
				checkOwnershipCycle(walk->parent, *address, "aggregate members cannot form an ownership cycle");
				unlinkPending(slot);
				slot->owner     = walk->parent;
				slot->binding   = address;
				slot->position  = 0;
				slot->temporary = 0;
			}
			break;
		case ClothOffer:
			// Only scopes exited by this return may supply a result's owner.
			if (slot->binding == address) {
				slot->pending  = walk->pending;
				if ((!slot->temporary && !slot->result) || !slot->position) slot->position = walk->position;
			}
			break;
		case ClothLocate:
			if (slot->temporary && slot->binding == address) slot->position = *walk->pending;
			break;
		case ClothExpose:
			if (slot->binding == address) {
				slot->temporary = 1;
				slot->position  = walk->position;
			}
			break;
		case ClothReserve:
			// Keep each result private until its destination is selected.
			// The ordinal survives the pending list used during return.
			if (slot->binding == address && slot->temporary) {
				slot->result    = (uint32_t)walk->parent;
				slot->temporary = 0;
			}
			break;
		case ClothSelect:
			if (slot->result && slot->result == walk->parent && (slot->binding == address || slot->binding == &inTransit)) {
				slot->result    = 0;
				slot->temporary = slot->binding == address;
			}
			break;
		case ClothProtect:
		case ClothProtectProjection:
			if ((slot->pending == walk->pending && slot->binding != walk->pending) ||
			    offeredClassAncestor(slot, address, walk->pending, walk->action == ClothProtectProjection))
				enqueue(slot, walk->pending, (uint32_t)*address);
			break;
		case ClothMarkReturn:
			slot->returnMark = walk->pending;
			break;
		case ClothClearReturn:
			if (slot->returnMark == walk->pending) slot->returnMark = NULL;
			break;
		case ClothPass:
			// The two walks enumerate the same value, even when one
			// uses embedded storage. Preserve the exact owning occurrence
			// of a repeated handle. No user code runs between the walks.
			if (slot->binding == address) {
				unlinkPending(slot);
				slot->binding   = &inAggregate;
				slot->owner     = 0;
				slot->position  = walk->position;
				slot->argument  = (uint32_t)walk->parent;
				slot->temporary = 0;
			}
			break;
		case ClothClaim:
		case ClothReceive:
			if (slot->result) break;
			if (slot->binding == &inAggregate) {
				if (slot->argument != walk->parent || slot->position != walk->position) break;
				slot->argument = 0;
			} else if (walk->action != ClothReceive || slot->binding != &inTransit || preferLater(walk, slot))
				break;
			slot->binding   = address;
			slot->temporary = walk->action == ClothReceive;
			slot->position  = slot->temporary ? walk->position : 0;
			break;
		case ClothExtract:
			// Selecting one child of a temporary result for a named local.
			if (slot->temporary && slot->binding == address && *address == walk->parent) {
				unlinkPending(slot);
				slot->binding   = walk->pending;
				slot->temporary = 0;
				*walk->pending  = *address;
			}
			break;
	}
}

static void visitMembers (void *storage, ClothMembers visit, struct MemberContext *walk) {
	if (!visit) {
		walk->retry = 1;
		clothRtObjectMember(storage, walk);
		return;
	}
	visit(storage, walk);
	if (walk->deferred) {
		walk->position = 0;
		walk->retry    = 1;
		visit(storage, walk);
	}
}

void clothRtObjectMembers (void *storage, ClothMembers visit, uint8_t action, uint64_t *pending, uint64_t parent, uint8_t access) {
	// Indirect stores may also target a local or class field with a separate owner slot.
	if (access & ClothRequireMember && !(access & ClothBorrowMember)) return;
	access &= ~ClothRequireMember;
	struct MemberContext walk = { .pending = pending, .parent = memberParent(parent, access), .action = action };
	lockRegistry();
	visitMembers(storage, visit, &walk);
	unlockRegistry();
}

void clothRtObjectFinish (uint64_t *pending, uint8_t transfer) {
	while (*pending) {
		lockRegistry();
		struct ObjectSlot *slot = &slots[*pending - 1];
		if (transfer) {
			unlinkPending(slot);
			slot->binding = &inTransit;
			unlockRegistry();
		} else
			destroyLocked(((uint64_t)slot->generation << 32) | *pending, slot);
	}
}

// Array growth moves the inline part of each cell. Update owners in the
// direction opposite the shift so a duplicate alias cannot move one twice.
static void moveMembers (ClothMembers visit, unsigned char *cell, uintptr_t old, size_t stride) {
	if ((uintptr_t)cell == old) return;
	struct MemberContext walk = { .base = (uintptr_t)cell, .old = old, .stride = stride };
	visit(cell, &walk);
}

void clothRtObjectShift (void *storage, ClothMembers visit, uintptr_t old, size_t index, size_t stride, void *removed, uint64_t parent, uint8_t access) {
	const ClothArray *array  = storage;
	unsigned char    *data   = array->data;
	const size_t      length = array->length;
	if (!stride || length > (size_t)PTRDIFF_MAX / stride || old > UINTPTR_MAX - length * stride) clothRtArrayCapacityOverflow();
	if (removed && index > length) clothRtArrayIndexOutOfBounds();
	lockRegistry();
	if (removed) {
		moveMembers(visit, removed, old + index * stride, stride);
		uint64_t             pending = 0;
		struct MemberContext take    = { .pending = &pending, .action = ClothCollect };
		visit(removed, &take);
		for (size_t i = index; i < length; ++i) moveMembers(visit, data + i * stride, old + (i + 1) * stride, stride);
		unlockRegistry();
		clothRtObjectFinish(&pending, 1);
		return;
	}
	// A reserve moves the entire prefix, with no inserted element.
	if (index > length) index = length;
	if ((uintptr_t)data != old)
		for (size_t i = 0; i < index; ++i) moveMembers(visit, data + i * stride, old + i * stride, stride);
	if (index < length) {
		for (size_t i = length - 1; i > index; --i) moveMembers(visit, data + i * stride, old + (i - 1) * stride, stride);
		struct MemberContext insert = { .action = ClothInstall, .parent = memberParent(parent, access) };
		visitMembers(data + index * stride, visit, &insert);
	}
	unlockRegistry();
}

// The value has already been stored. Install its owner before running
// any old destructor, which may write this field or delete the parent.
static void storeOwned (const uint64_t parent, uint64_t *owner, const uint64_t handle) {
	lockRegistry();
	if (parent) lookup(parent, ClothBorrowDirectSelf);
	const uint64_t     old      = *owner;
	struct ObjectSlot *previous = matchingSlot(old);
	struct ObjectSlot *next     = matchingSlot(handle);
	// Copying an alias through a borrowed local changes only its value.
	// The caller keeps its cleanup slot until a fresh value replaces it.
	const int fresh = next && next->state == Live && next->temporary;
	if ((!parent && !fresh) || (previous && previous->binding == owner && old == handle)) {
		unlockRegistry();
		return;
	}
	*owner = 0;
	if (fresh) {
		checkOwnershipCycle(parent, handle, "class fields cannot form an ownership cycle");
		unlinkPending(next);
		next->owner     = parent;
		next->binding   = owner;
		next->temporary = 0;
		*owner          = handle;
	}
	if (previous && previous->state == Live && previous->binding == owner && previous->owner == parent) {
		destroyLocked(old, previous);
		return;
	}
	unlockRegistry();
}

void clothRtObjectField (const uint64_t parent, uint64_t *owner, const uint64_t handle) {
	storeOwned(parent, owner, handle);
}

void clothRtObjectStoreBorrow (const uint64_t owner, const uint8_t access, const uint64_t handle) {
	if (access == ClothBorrowLocal) storeOwned(0, (uint64_t *)(uintptr_t)owner, handle);
}

void clothRtObjectDelete (const uint64_t handle, const uint64_t authority) {
	if (!handle) return;
	lockRegistry();
	struct ObjectSlot *slot = lookup(handle, 0);
	if (slot->state == BoxedNumber || slot->state == ConstrainedNumber) failLocked("cannot delete a boxed number");
	if (authority) lookup(authority, 1);
	if ((slot->binding ? 0 : slot->owner) != authority) failLocked("only the owning list can delete its object");
	destroyLocked(handle, slot);
}

static struct ObjectSlot *writableList (const uint64_t owner) {
	struct ObjectSlot *list = lookup(owner, 1);
	if (list->cleaning) failLocked("cannot mutate an owning list during cleanup");
	return list;
}

void clothRtObjectAcquire (const uint64_t owner, const uint64_t child) {
	lockRegistry();
	writableList(owner);
	struct ObjectSlot *item = lookup(child, 0);
	if (item->owner && !item->binding) failLocked("class instance already belongs to an owning list");
	checkOwnershipCycle(owner, child, "owning lists cannot form an ownership cycle");
	detachBinding(item);
	item->owner = owner;
	unlockRegistry();
}

void clothRtObjectRelease (const uint64_t owner, const uint64_t child) {
	lockRegistry();
	writableList(owner);
	struct ObjectSlot *item = lookup(child, 0);
	if (item->owner != owner || item->binding) failLocked("only the owning list can release its object");
	item->owner   = 0;
	item->binding = &inTransit;
	unlockRegistry();
}

void clothRtObjectCheckMutation (const uint64_t owner) {
	lockRegistry();
	writableList(owner);
	unlockRegistry();
}

void clothRtObjectSetCleanup (const uint64_t owner, const uint8_t active) {
	lockRegistry();
	struct ObjectSlot *list = lookup(owner, 1);
	if (active && list->cleaning) failLocked("cannot mutate an owning list during cleanup");
	list->cleaning = active != 0;
	unlockRegistry();
}

void clothRtObjectConfigure (const uint64_t self, const ClothDispatch *dispatch) {
	lockRegistry();
	struct ObjectSlot *slot = lookup(self, 0);
	slot->dispatch          = dispatch;
	if (dispatch->initial) activate(slot, dispatch->initial);
	unlockRegistry();
}

static ClothMethod lookupMethod (const struct ObjectSlot *slot, const size_t index) {
	ClothMethod method = slot->dispatch->methods[index];
	if (!method) {
		for (const struct Activation *entry = slot->active; entry; entry = entry->next) {
			ClothMethod candidate = entry->state->methods[index];
			if (!candidate) continue;
			if (method) failLocked("method is ambiguous across active states");
			method = candidate;
		}
	}
	if (!method) failLocked("method is unavailable in the active state");
	return method;
}

ClothMethod clothRtObjectMethod (const uint64_t self, const size_t index, const uint8_t directSelf) {
	lockRegistry();
	const ClothMethod method = lookupMethod(lookup(self, directSelf), index);
	unlockRegistry();
	return method;
}

ClothMethod clothRtNumberStateMethod (const uint64_t self, const size_t index, const uint8_t directSelf, const void *tag, ClothMethod boxedMethod) {
	lockRegistry();
	if (self <= LAST_INLINE_INT) failLocked("method is unavailable in the active state");
	struct ObjectSlot *slot = lookup(self, directSelf);
	ClothMethod        method;
	if (slot->dispatch)
		method = lookupMethod(slot, index);
	else if (*activationLink(slot, tag))
		method = boxedMethod;
	else
		failLocked("method is unavailable in the active state");
	unlockRegistry();
	return method;
}

uint8_t clothRtObjectBeginInitial (const uint64_t self, const void *concreteType) {
	lockRegistry();
	struct ObjectSlot       *slot    = lookup(self, 0);
	const struct Activation *initial = slot->dispatch->initial ? *activationLink(slot, slot->dispatch->initial->tag) : NULL;
	const uint8_t            begin   = slot->types[0] == concreteType && initial && !initial->entered;
	unlockRegistry();
	return begin;
}

const void *clothRtObjectState (const uint64_t self, const uint8_t directSelf) {
	if (self <= LAST_INLINE_INT) return NULL;
	lockRegistry();
	const struct ObjectSlot *slot = lookup(self, directSelf);
	const void              *tag  = slot->active ? slot->active->state->tag : NULL;
	unlockRegistry();
	return tag;
}

uint8_t clothRtObjectHasState (const uint64_t self, const void *tag, const uint8_t directSelf) {
	if (self <= LAST_INLINE_INT) return 0;
	lockRegistry();
	const uint8_t found = *activationLink(lookup(self, directSelf), tag) != NULL;
	unlockRegistry();
	return found;
}

void clothRtObjectLeave (const uint64_t self, const void *tag) {
	lockRegistry();
	struct ObjectSlot *slot = lookup(self, 0);
	if (slot->state != Live) failLocked("cannot change the states of this object");
	struct Activation **link = activationLink(slot, tag);
	struct Activation *entry = *link;
	if (entry) *link = entry->next;
	unlockRegistry();
	if (entry) removeActivation(&entry);
}

void *clothRtObjectEnter (const uint64_t self, const void *tag, const size_t bytes, const size_t alignment, const ClothDispose dispose) {
	lockRegistry();
	struct ObjectSlot *slot = lookup(self, 0);
	if (!slot->dispatch) failLocked("state is unavailable on this class");
	const ClothState *state = slot->dispatch->states;
	while (state->tag && state->tag != tag) ++state;
	if (!state->tag) failLocked("state is unavailable on this class");
	struct Activation *entry = activate(slot, state);
	struct Activation  old   = *entry;
	entry->block             = NULL;
	entry->entered           = 1;
	entry->dispose           = dispose;
	void *payload            = bytes ? allocateBlock(&entry->block, bytes, alignment) : NULL;
	entry->payload           = payload;
	unlockRegistry();
	// Disposing an aggregate can call a child's destructor. It can remove
	// this state, replace it again or even delete the host.
	if (old.payload) {
		freePayload(&old);
		lockRegistry();
		const struct Activation *current = *activationLink(lookup(self, 0), tag);
		if (!current || current->payload != payload) failLocked("state changed during payload cleanup");
		unlockRegistry();
	}
	return payload;
}

void *clothRtObjectPayload (const uint64_t self, const void *tag) {
	lockRegistry();
	const struct Activation *entry = *activationLink(lookup(self, 1), tag);
	if (!entry || !entry->entered) failLocked("state payload is unavailable");
	void *payload = entry->payload;
	unlockRegistry();
	return payload;
}
