// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/text.h>

#include <assert.h>
#include <runtime.h>
#include <string.h>

int main (int argc, char **argv) {
	size_t     count;
	ClothText *arguments = clothRtProcessArguments(argc, argv, &count);
	assert(count == 1);
	ClothText copy = clothTextRetain(arguments[0]);
#ifdef _WIN32
	assert(copy.owner);
#else
	assert(!copy.owner && copy.data == (const unsigned char *)argv[1]);
#endif
	clothRtReleaseArguments(arguments, count);
	assert(copy.length == 8 && !memcmp(copy.data, "retained", 8));
	clothTextRelease(&copy);
}
