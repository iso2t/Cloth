// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/driver/EntryPoint.rst

#include "runtime_internal.h"
#include <cloth/text.h>

#include <runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#	include <wchar.h>
#	include <windows.h> // IWYU pragma: keep
// These API declarations use the Win32 types above.
#	include <processenv.h>
#	include <shellapi.h>
#endif

_Static_assert(offsetof(ClothText, length) == sizeof(size_t) && offsetof(ClothText, owner) == 2 * sizeof(size_t) && sizeof(ClothText) == 3 * sizeof(size_t),
               "Cloth string descriptor layout");

static _Noreturn void argumentError (void) {
	fputs("Cloth runtime error: invalid Unicode in process arguments\n", stderr);
	exit(1);
}

#ifndef _WIN32
static void validateUtf8 (const unsigned char *text) {
	while (*text) {
		const unsigned char lead = *text++;
		if (lead < 0x80) continue;
		if (lead < 0xc2 || lead > 0xf4) argumentError();
		const unsigned count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
		// Reject overlong forms, surrogate code points and values above U+10FFFF.
		if ((lead == 0xe0 && *text < 0xa0) || (lead == 0xed && *text >= 0xa0) || (lead == 0xf0 && *text < 0x90) || (lead == 0xf4 && *text >= 0x90))
			argumentError();
		for (unsigned index = 0; index < count; ++index) {
			if ((*text & 0xc0) != 0x80) argumentError();
			++text;
		}
	}
}
#endif

ClothText *clothRtProcessArguments (int argc, char **argv, size_t *count) {
#ifdef _WIN32
	(void)argv;
	wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (!wide) clothRtArrayAllocationFailed();
#else
	// Validation can exit. Check the borrowed bytes before allocating descriptors.
	for (int index = 1; index < argc; ++index) validateUtf8((const unsigned char *)argv[index]);
#endif
	*count               = argc > 1 ? (size_t)(argc - 1) : 0;
	ClothText *arguments = *count ? calloc(*count, sizeof(*arguments)) : NULL;
	if (*count && !arguments) {
#ifdef _WIN32
		LocalFree(wide);
#endif
		clothRtArrayAllocationFailed();
	}
	for (size_t index = 0; index < *count; ++index) {
#ifdef _WIN32
		if (!clothArgumentText(&arguments[index], wide[index + 1])) {
			LocalFree(wide);
			clothRtReleaseArguments(arguments, index);
			argumentError();
		}
#else
		const char *text = argv[index + 1];
		arguments[index] = (ClothText){ .data = (const unsigned char *)text, .length = strlen(text) };
#endif
	}
#ifdef _WIN32
	LocalFree(wide);
#endif
	return arguments;
}

void clothRtReleaseArguments (ClothText *arguments, const size_t count) {
	for (size_t index = 0; index < count; ++index) clothTextRelease(&arguments[index]);
	free(arguments);
}
