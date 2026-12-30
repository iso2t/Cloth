// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/backend/Intrinsics.rst

#ifndef _WIN32
#	define _FILE_OFFSET_BITS 64
#	define _POSIX_C_SOURCE   200809L
#endif

#include "runtime_internal.h"
#include <cloth/array.h>
#include <cloth/object.h>
#include <cloth/text.h>

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#	include <io.h>
#	include <limits.h>
#	include <wchar.h>
#	include <windows.h> // IWYU pragma: keep
// These API declarations use the Win32 types above.
#	include <fileapi.h>
#	include <stringapiset.h>
#	include <winbase.h>
#	include <winnls.h>
typedef wchar_t NativePathChar;

enum { PathCapacity = 32768 };
#else
#	include <dirent.h>
#	include <limits.h>
typedef char NativePathChar;
#	ifdef PATH_MAX
enum { PathCapacity = PATH_MAX };
#	else
enum { PathCapacity = 4096 };
#	endif
#endif

// The emitter maps these results to the checked FileError case tags.
enum FileResult { Ok, InvalidPath, NotFound, PermissionDenied, OpenFailed, AlreadyOpen, NotOpen, ReadFailed, SeekFailed, WriteFailed };

struct Request {
	const ClothText  *path;
	ClothArray       *output;
	ClothText        *text;
	uint8_t          *valid;
	const ClothArray *input;
	size_t            limit;
	int64_t           offset;
	bool              writable;
	enum FileResult   result;
};

static void disposeFile (void *resource) {
	(void)fclose(resource);
}

// Borrow the buffer only through the native lookup. Never wait for a
// potentially blocking open or overwrite a name in a nested call.
static NativePathChar pathBuffer[PathCapacity];
static atomic_flag    pathInUse = ATOMIC_FLAG_INIT;

static NativePathChar *reservePath (size_t units) {
	if (units <= PathCapacity && !atomic_flag_test_and_set_explicit(&pathInUse, memory_order_acquire)) return pathBuffer;
	return malloc(units * sizeof(NativePathChar));
}

static void releasePath (NativePathChar *name) {
	if (name == pathBuffer)
		atomic_flag_clear_explicit(&pathInUse, memory_order_release);
	else
		free(name);
}

static enum FileResult copyNativePath (const ClothText path, NativePathChar **out) {
	if (!path.length || path.length > (size_t)PTRDIFF_MAX - 1) return InvalidPath;
#ifdef _WIN32
	if (path.length > INT_MAX) return InvalidPath;
#endif
	if (memchr(path.data, 0, path.length)) return InvalidPath;
#ifdef _WIN32
	const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)path.data, (int)path.length, NULL, 0);
	if (!length || (size_t)length >= (size_t)PTRDIFF_MAX / sizeof(wchar_t)) return InvalidPath;
	wchar_t *name = reservePath((size_t)length + 1);
	if (!name) return OpenFailed;
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)path.data, (int)path.length, name, length) != length) {
		releasePath(name);
		return InvalidPath;
	}
	name[length] = 0;
#else
	char *name = reservePath(path.length + 1);
	if (!name) return OpenFailed;
	memcpy(name, path.data, path.length);
	name[path.length] = 0;
#endif
	*out = name;
	return Ok;
}

static enum FileResult openStream (FILE **stream, bool writable, const ClothText path) {
	NativePathChar       *name;
	const enum FileResult result = copyNativePath(path, &name);
	if (result != Ok) return result;
#ifdef _WIN32
	*stream = _wfopen(name, writable ? L"wb" : L"rb");
#else
	*stream = fopen(name, writable ? "wb" : "rb");
#endif
	const int error = errno;
	releasePath(name);
	if (*stream) return Ok;
	// POSIX supplies these constants in <errno.h>. glibc defines them in a private kernel header.
	// NOLINTNEXTLINE(misc-include-cleaner)
	return error == ENOENT || error == ENOTDIR ? NotFound : error == EACCES || error == EPERM ? PermissionDenied : OpenFailed;
}

#ifdef _WIN32
static HANDLE openPathHandle (const NativePathChar *name, DWORD access) {
	return CreateFileW(name, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
}
#endif

static int32_t directoryStatus (const NativePathChar *name) {
#ifdef _WIN32
	const HANDLE handle = openPathHandle(name, FILE_READ_ATTRIBUTES);
	if (handle == INVALID_HANDLE_VALUE) {
		const DWORD error = GetLastError();
		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY ? 0 : -1;
	}
	BY_HANDLE_FILE_INFORMATION info;
	const BOOL                 found = GetFileInformationByHandle(handle, &info);
	CloseHandle(handle);
	if (!found) return -1;
	return (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
	struct stat info;
	if (stat(name, &info) == 0) return S_ISDIR(info.st_mode) != 0;
	return errno == ENOENT || errno == ENOTDIR ? 0 : -1;
#endif
}

int32_t clothRtPathDirectoryStatus (const ClothText *path) {
	NativePathChar *name;
	if (copyNativePath(*path, &name) != Ok) return -1;
	const int32_t result = directoryStatus(name);
	releasePath(name);
	return result;
}

static bool appendDirectoryName (ClothArray *entries, unsigned char *data, size_t length) {
	const ClothArray bytes = { .data = data, .length = length };
	ClothText        name;
	if (!clothRtDecodeUtf8(&name, &bytes)) return false;
	clothRtArrayAppend(entries, &name, sizeof(name), _Alignof(ClothText));
	return true;
}

#ifdef _WIN32
static bool appendDirectoryBatch (ClothArray *entries, const FILE_ID_BOTH_DIR_INFO *entry, ClothArray *utf8) {
	for (;;) {
		const int units = (int)(entry->FileNameLength / sizeof(WCHAR));
		// Each UTF-16 code unit needs at most three UTF-8 bytes.
		const int capacity = 3 * units;
		clothRtArrayReserve(utf8, (size_t)capacity, 1, 1);
		const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, entry->FileName, units, (char *)utf8->data, capacity, NULL, NULL);
		if (!length || !appendDirectoryName(entries, utf8->data, (size_t)length)) return false;
		if (!entry->NextEntryOffset) return true;
		entry = (const FILE_ID_BOTH_DIR_INFO *)((const unsigned char *)entry + entry->NextEntryOffset);
	}
}

static bool readDirectory (HANDLE directory, ClothArray *entries) {
	_Alignas(8) unsigned char batch[16 * 1024];
	ClothArray                utf8 = { 0 };
	bool                      success;
	for (;;) {
		if (!GetFileInformationByHandleEx(directory, FileIdBothDirectoryInfo, batch, sizeof(batch))) {
			const DWORD error = GetLastError();
			// An opened directory with no records can report FILE_NOT_FOUND on the first query.
			success = error == ERROR_NO_MORE_FILES || (!entries->length && error == ERROR_FILE_NOT_FOUND);
			break;
		}
		if (!appendDirectoryBatch(entries, (const FILE_ID_BOTH_DIR_INFO *)batch, &utf8)) {
			success = false;
			break;
		}
	}
	clothRtArrayRelease(&utf8);
	return success;
}
#else
static bool readDirectory (DIR *directory, ClothArray *entries) {
	for (;;) {
		errno                = 0;
		struct dirent *entry = readdir(directory);
		if (!entry) return errno == 0;
		if (!appendDirectoryName(entries, (unsigned char *)entry->d_name, strlen(entry->d_name))) return false;
	}
}
#endif

static bool closeDirectory (void *directory) {
#ifdef _WIN32
	return CloseHandle(directory) != 0;
#else
	return closedir(directory) == 0;
#endif
}

static void disposeDirectory (void *directory) {
	(void)closeDirectory(directory);
}

static void openSearch (void **resource, void *argument) {
	struct Request *request = argument;
	if (*resource) {
		request->result = AlreadyOpen;
		return;
	}
	NativePathChar *name;
	request->result = copyNativePath(*request->path, &name);
	if (request->result != Ok) return;
#ifdef _WIN32
	HANDLE directory = openPathHandle(name, FILE_LIST_DIRECTORY);
	if (directory != INVALID_HANDLE_VALUE) *resource = directory;
#else
	*resource = opendir(name);
#endif
	releasePath(name);
	if (!*resource) request->result = OpenFailed;
}

static void readSearch (void **resource, void *argument) {
	struct Request *request = argument;
	if (!*resource || !readDirectory(*resource, request->output)) request->result = ReadFailed;
}

static void closeSearch (void **resource, void *argument) {
	bool *success = argument;
	*success      = *resource && closeDirectory(*resource);
	// Even a failed close consumes the handle. Scope cleanup must not retry it.
	*resource = NULL;
}

static void releaseNames (ClothArray *entries) {
	ClothText *names = (ClothText *)entries->data;
	for (size_t i = 0; i < entries->length; ++i) clothTextRelease(names + i);
	clothRtArrayRelease(entries);
}

uint8_t clothRtDirectoryOpen (uint64_t handle, const ClothText *path) {
	struct Request request = { .path = path };
	clothRtObjectResource(handle, openSearch, &request, disposeDirectory);
	return request.result == Ok;
}

uint8_t clothRtDirectoryRead (uint64_t handle, ClothArray *out) {
	struct Request request = { .output = out };
	clothRtObjectResource(handle, readSearch, &request, disposeDirectory);
	if (request.result != Ok) releaseNames(out);
	return request.result == Ok;
}

uint8_t clothRtDirectoryClose (uint64_t handle) {
	bool success;
	clothRtObjectResource(handle, closeSearch, &success, disposeDirectory);
	return success;
}

// Older objects call the single-operation entry point. Give their search
// the same owner and preserve the all-or-nothing result on close failure.
uint8_t clothRtPathReadDirectory (ClothArray *out, const ClothText *path) {
	uint64_t search = 0;
	clothRtObjectBind(&search, clothRtNewIdentity(), 1);
	bool success = clothRtDirectoryOpen(search, path) && clothRtDirectoryRead(search, out);
	if (success && !clothRtDirectoryClose(search)) {
		releaseNames(out);
		success = false;
	}
	clothRtObjectCleanup(&search, 0);
	return success;
}

static void openFile (void **resource, uint8_t *writable, void *argument) {
	struct Request *request = argument;
	if (*resource) {
		request->result = AlreadyOpen;
		return;
	}
	FILE *stream    = NULL;
	request->result = openStream(&stream, request->writable, *request->path);
	if (request->result == Ok) {
		*resource = stream;
		*writable = request->writable;
	}
}

// Treat the remaining regular-file size as a hint only. Pipes, pseudo-files
// and files that change during a read still use the streaming path.
static size_t remainingBytes (FILE *stream) {
#ifdef _WIN32
	struct _stat64 info;
	if (_fstat64(_fileno(stream), &info) || (info.st_mode & _S_IFMT) != _S_IFREG) return 0;
	const int64_t position = _ftelli64(stream);
#else
	struct stat info;
	if (fstat(fileno(stream), &info) || !S_ISREG(info.st_mode)) return 0;
	const off_t position = ftello(stream);
#endif
	if (position < 0 || info.st_size <= position) return 0;
	const uint64_t length = (uint64_t)(info.st_size - position);
	// Bound speculative allocation even for a huge sparse file.
	const size_t maximum = (size_t)8 * 1024 * 1024;
	return length > maximum ? maximum : (size_t)length;
}

static void readFile (void **resource, uint8_t *writable, void *argument) {
	struct Request *request = argument;
	FILE           *file    = *resource;
	if (!file) {
		request->result = NotOpen;
		return;
	}
	if (*writable) {
		request->result = ReadFailed;
		return;
	}
	if (request->text) {
		size_t hint = request->limit ? remainingBytes(file) : 0;
		if (!clothReadText(file, request->limit, hint, request->text, request->valid)) request->result = ReadFailed;
		return;
	}
	unsigned char buffer[8192];
	ClothArray   *bytes = request->output;
	while (bytes->length < request->limit) {
		const size_t left   = request->limit - bytes->length;
		const size_t wanted = left < sizeof(buffer) ? left : sizeof(buffer);
		const size_t size   = fread(buffer, 1, wanted, file);
		if (size) {
			clothRtArrayReserve(bytes, bytes->length + size, 1, 1);
			memcpy(bytes->data + bytes->length, buffer, size);
			bytes->length += size;
		}
		if (size < wanted) {
			if (ferror(file)) {
				clothRtArrayRelease(bytes);
				request->result = ReadFailed;
			}
			break;
		}
	}
}

static void writeFile (void **resource, uint8_t *writable, void *argument) {
	struct Request *request = argument;
	FILE           *file    = *resource;
	if (!file) {
		request->result = NotOpen;
		return;
	}
	if (!*writable) {
		request->result = WriteFailed;
		return;
	}
	const ClothArray *bytes = request->input;
	if (!bytes->length) return;
	clearerr(file);
	if (fwrite(bytes->data, 1, bytes->length, file) != bytes->length || ferror(file)) request->result = WriteFailed;
}

static void seekFile (void **resource, uint8_t *writable, void *argument) {
	(void)writable;
	struct Request *request = argument;
	FILE           *file    = *resource;
	if (!file) {
		request->result = NotOpen;
		return;
	}
	if (request->offset < 0) {
		request->result = SeekFailed;
		return;
	}
#ifdef _WIN32
	// The Windows CRT can report a successful seek on a pipe.
	const HANDLE handle = (HANDLE)_get_osfhandle(_fileno(file));
	const int    failed = GetFileType(handle) != FILE_TYPE_DISK || _fseeki64(file, request->offset, SEEK_SET) != 0;
#else
	const int failed = fseeko(file, request->offset, SEEK_SET) != 0;
#endif
	if (failed) request->result = SeekFailed;
}

static void closeFile (void **file, uint8_t *writable, void *argument) {
	enum FileResult *result = argument;
	if (!*file) {
		*result = NotOpen;
		return;
	}
	*result = fclose(*file) != 0 && *writable ? WriteFailed : Ok;
	*file   = NULL;
}

int32_t clothRtFileOpen (const uint64_t handle, const ClothText *path) {
	struct Request request = { .path = path };
	clothTaggedResource(handle, openFile, &request, disposeFile);
	return request.result;
}

int32_t clothRtFileOpenWrite (const uint64_t handle, const ClothText *path) {
	struct Request request = { .path = path, .writable = true };
	clothTaggedResource(handle, openFile, &request, disposeFile);
	return request.result;
}

int32_t clothRtFileRead (const uint64_t handle, const size_t limit, ClothArray *bytes) {
	struct Request request = { .output = bytes, .limit = limit };
	clothTaggedResource(handle, readFile, &request, disposeFile);
	return request.result;
}

int32_t clothRtFileReadText (uint64_t handle, size_t limit, ClothText *out, uint8_t *valid) {
	*valid                 = 0;
	*out                   = (ClothText){ 0 };
	struct Request request = { .text = out, .valid = valid, .limit = limit };
	clothTaggedResource(handle, readFile, &request, disposeFile);
	return request.result;
}

int32_t clothRtFileWrite (const uint64_t handle, const ClothArray *bytes) {
	struct Request request = { .input = bytes };
	clothTaggedResource(handle, writeFile, &request, disposeFile);
	return request.result;
}

int32_t clothRtFileSeek (const uint64_t handle, const int64_t byteOffset) {
	struct Request request = { .offset = byteOffset };
	clothTaggedResource(handle, seekFile, &request, disposeFile);
	return request.result;
}

int32_t clothRtFileCloseChecked (const uint64_t handle) {
	enum FileResult result = Ok;
	clothTaggedResource(handle, closeFile, &result, disposeFile);
	return result;
}

int32_t clothRtFileClose (const uint64_t handle) {
	// The original read-only close ABI can only return Ok or NotOpen.
	const int32_t result = clothRtFileCloseChecked(handle);
	return result == WriteFailed ? Ok : result;
}
