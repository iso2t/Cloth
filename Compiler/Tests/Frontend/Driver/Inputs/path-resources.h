// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#ifndef _WIN32
#	define _FILE_OFFSET_BITS 64
#	define _POSIX_C_SOURCE   200809L
#	include <dirent.h>
#else
#	include <windows.h>
#endif

#include <cloth/text.h>

#include <stdlib.h>

// Only files.c sees these wrappers. Ignore allocations inside libc, the
// object registry and the arrays and strings returned to the caller.
size_t pathAllocations, directoryCloses;
int    failRead, failClose;

static void *countAllocation (size_t bytes) {
	++pathAllocations;
	return malloc(bytes);
}

static uint8_t decodeName (ClothText *out, const ClothArray *bytes) {
	if (failRead && !--failRead) return 0;
	return clothRtDecodeUtf8(out, bytes);
}

#ifdef _WIN32
static BOOL countClose (HANDLE handle) {
	++directoryCloses;
	return CloseHandle(handle) && !failClose;
}

#	define CloseHandle countClose
#else
static int countClose (DIR *directory) {
	++directoryCloses;
	return closedir(directory) || failClose ? -1 : 0;
}

#	define closedir countClose
#endif

#define clothRtDecodeUtf8 decodeName
#define malloc            countAllocation
