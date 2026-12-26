// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Inspect the registry between Cloth statements. Shutdown releases even
// abandoned boxes, so leak checks at process exit alone cannot catch them.
#include "format-allocations.h"

// The allocation counter must be in scope when object.c is compiled.
#include "../../../../Runtime/src/object.c"

size_t formatAllocations;

size_t liveNumbers (void) {
	size_t live = 0;
	for (size_t i = 0; i < count; ++i)
		if (slots[i].state == BoxedNumber || slots[i].state == ConstrainedNumber) ++live;
	return live;
}
