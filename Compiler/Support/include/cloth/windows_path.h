// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef CLOTH_SUPPORT_WINDOWS_PATH_H
#define CLOTH_SUPPORT_WINDOWS_PATH_H

#include <cloth/native_buffer.h>

#include <errno.h>
#include <windows.h>

// The caller borrows the terminated path until the next use of storage.
static inline int widePath (uintptr_t storage, const char *name, const wchar_t **result) {
	int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, NULL, 0);
	if (!count) return EINVAL;
	wchar_t *path = reserveNative(storage, count, sizeof(*path));
	if (!path) return ENOMEM;
	if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, path, count)) return EINVAL;
	*result = path;
	return 0;
}

#endif
