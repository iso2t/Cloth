// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/object.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>

struct Fields { uint64_t first, second; };
static uint64_t parent, handles[5];
static unsigned destroyed[5], disposed[5];
static const char *mode;

static void dispose (void *storage) {
	const unsigned id = *(unsigned *)storage;
	assert(id > 0 && id < 5);
	++disposed[id];
}

static void destroy (uint64_t self) {
	const unsigned id = *(unsigned *)clothRtObjectData(self, 1);
	assert(id > 0 && id < 5 && self == handles[id]);
	++destroyed[id];
	if (id != 1) return;
	if (!strcmp(mode, "self")) clothRtObjectData(self, 0);
	struct Fields *fields = clothRtObjectData(parent, 0);
	assert(fields->first == handles[3] && fields->second == handles[2]);
	clothRtObjectField(parent, &fields->second, 0);
	if (!strcmp(mode, "nested")) clothRtObjectField(parent, &fields->first, 0);
	// Relocate the registry while an outer destroyLocked call is suspended.
	for (unsigned i = 0; i < 64; ++i) {
		const uint64_t temporary = clothRtObjectCreate(1, 1, NULL, NULL, NULL);
		clothRtObjectDelete(temporary, 0);
	}
}

static uint64_t child (unsigned id) {
	const uint64_t handle = clothRtObjectCreate(sizeof(unsigned), _Alignof(unsigned), NULL, destroy, dispose);
	*(unsigned *)clothRtObjectData(handle, 0) = id;
	handles[id] = handle;
	return handle;
}

static void install (uint64_t *field, unsigned id) {
	uint64_t temporary = 0;
	const uint64_t handle = child(id);
	clothRtObjectBind(&temporary, handle, 1);
	assert(temporary == handle);
	clothRtObjectField(parent, field, handle);
	assert(*field == handle || (id == 3 && !strcmp(mode, "nested") && !*field));
}

int main (int argc, char **argv) {
	if (argc != 2) return 2;
	mode = argv[1];
	parent = clothRtObjectCreate(sizeof(struct Fields), _Alignof(struct Fields), NULL, NULL, NULL);
	struct Fields *fields = clothRtObjectData(parent, 0);
	install(&fields->first, 1);
	install(&fields->second, 2);
	install(&fields->first, 3);
	assert(destroyed[1] == 1 && disposed[1] == 1);
	assert(destroyed[2] == 1 && disposed[2] == 1);
	if (!strcmp(mode, "stale")) clothRtObjectData(handles[2], 0);
	assert(fields->first == (!strcmp(mode, "nested") ? 0 : handles[3]));
	if (fields->first) install(&fields->first, 4);
	if (fields->first) clothRtObjectField(parent, &fields->first, 0);
	for (unsigned id = 1; id < 5; ++id) {
		if (id == 4 && !strcmp(mode, "nested")) continue;
		assert(destroyed[id] == 1 && disposed[id] == 1);
	}
	clothRtObjectDelete(parent, 0);
	return 42;
}
