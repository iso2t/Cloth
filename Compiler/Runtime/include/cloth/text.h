// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "abi.h"
#include "array.h"

#ifdef __cplusplus
extern "C" {
#endif

// A null owner denotes externally managed immutable bytes, including literals.
// The allocation supplies the callback so native code can also copy literal-only strings without linking a runtime.
typedef struct ClothTextOwner {
	void (*reference)(struct ClothTextOwner *owner, int32_t change);
} ClothTextOwner;

typedef struct CLOTH_C_NAME(text) {
	const unsigned char *data;
	size_t               length;
	ClothTextOwner      *owner;
} ClothText;

// Text-producing functions transfer one reference to the caller. Inputs are borrowed.
static inline ClothText clothTextRetain (ClothText value) {
	if (value.owner) value.owner->reference(value.owner, 1);
	return value;
}

static inline void clothTextRelease (ClothText *value) {
	if (value->owner) value->owner->reference(value->owner, -1);
	memset(value, 0, sizeof(*value));
}

typedef enum CLOTH_C_NAME(character_test) { ClothWhitespace, ClothLetter, ClothDigit, ClothLetterOrDigit, ClothUpper, ClothLower } ClothCharacterTest;

typedef enum CLOTH_C_NAME(text_end) { ClothStart = 1, ClothEnd = 2, ClothBoth = 3 } ClothTextEnd;

#define CLOTH_WHITESPACE      ClothWhitespace
#define CLOTH_LETTER          ClothLetter
#define CLOTH_DIGIT           ClothDigit
#define CLOTH_LETTER_OR_DIGIT ClothLetterOrDigit
#define CLOTH_UPPER           ClothUpper
#define CLOTH_LOWER           ClothLower
#define CLOTH_START           ClothStart
#define CLOTH_END             ClothEnd
#define CLOTH_BOTH            ClothBoth

CLOTH_RT_API(uint8_t, clothRtDecodeUtf8, decode_utf8, ClothText *result, const ClothArray *bytes);
CLOTH_RT_API(void, clothRtEncodeUtf8, encode_utf8, ClothArray *out, const ClothText *value);
CLOTH_RT_API(void, clothRtTextJoin, text_join, ClothText *result, const ClothText *parts, size_t count);
// Private std::String writer. An empty target measures bytes. A reservation
// exposes no bytes until finish publishes the fully initialized result.
CLOTH_RT_API(void, clothRtTextReserve, text_reserve, ClothText *out, size_t capacity);
CLOTH_RT_API(size_t, clothRtTextWriteScalar, text_write_scalar, const ClothText *target, size_t offset, int32_t scalar);
CLOTH_RT_API(size_t, clothRtTextWritePart, text_write_part, const ClothText *target, size_t offset, const ClothText *part);
CLOTH_RT_API(void, clothRtTextFinish, text_finish, ClothText *out, const ClothText *target);
CLOTH_RT_API(void, clothRtFormatParts, format_parts, ClothArray *out, const ClothText *pattern, size_t count);
// Generated code owns this unpublished output as a byte array until finish
// transfers its allocation to a string. Field slices borrow the pattern.
CLOTH_RT_API(void, clothRtFormatCheck, format_check, const ClothText *pattern, size_t count);
CLOTH_RT_API(uint8_t, clothRtFormatNext, format_next, ClothText *spec, ClothArray *buffer, const ClothText *pattern, size_t *offset);
CLOTH_RT_API(void, clothRtFormatAppend, format_append, ClothArray *buffer, const ClothText *value);
CLOTH_RT_API(void, clothRtFormatFinish, format_finish, ClothText *out, ClothArray *buffer);
CLOTH_RT_API(void, clothRtAppendTextField, append_text_field, ClothArray *buffer, const ClothText *field, const ClothText *value);
CLOTH_RT_API(void, clothRtAppendInteger, append_integer, ClothArray *buffer, const ClothText *field, size_t index, const ClothText *type,
             const unsigned char *bits, uint32_t width, uint8_t isSigned);
CLOTH_RT_API(void, clothRtAppendChar, append_char, ClothArray *buffer, const ClothText *field, size_t index, const ClothText *type, int32_t scalar);
CLOTH_RT_API(void, clothRtAppendFloat, append_float, ClothArray *buffer, const ClothText *field, size_t index, const ClothText *type, double value,
             uint32_t width);
CLOTH_RT_API(void, clothRtAppendFloatBits, append_float_bits, ClothArray *buffer, const ClothText *field, size_t index, const ClothText *type, const void *bits,
             uint32_t width);
CLOTH_RT_API(void, clothRtFormatTextField, format_text_field, ClothText *out, const ClothText *spec, const ClothText *value);
CLOTH_RT_API(void, clothRtFormatCharField, format_char_field, ClothText *out, const ClothText *spec, size_t index, const ClothText *type, int32_t scalar);
CLOTH_RT_API(void, clothRtFormatIntegerField, format_integer_field, ClothText *out, const ClothText *spec, size_t index, const ClothText *type,
             const unsigned char *bits, uint32_t width, uint8_t isSigned);
CLOTH_RT_API(void, clothRtTextFloatBits, text_float_bits, ClothText *out, const ClothText *field, size_t index, const ClothText *type, const void *bits,
             uint32_t width);
CLOTH_RT_API(void, clothRtFormatFloatField, format_float_field, ClothText *out, const ClothText *spec, size_t index, const ClothText *type, double value);
CLOTH_RT_API(void, clothRtFormatTypeError, format_type_error, const ClothText *spec, size_t index, const ClothText *type);
CLOTH_RT_API(void, clothRtTextWrite, text_write, const ClothText *value, uint8_t newline);
CLOTH_RT_API(void, clothRtTextWriteError, text_write_error, const ClothText *value);
CLOTH_RT_API(uint8_t, clothRtTextInput, text_input, ClothText *result, const ClothText *prompt);
CLOTH_RT_API(void, clothRtTextInteger, text_integer, ClothText *out, const unsigned char *bits, uint32_t width, uint8_t isSigned, int32_t radix);
CLOTH_RT_API(void, clothRtTextFloat, text_float, ClothText *out, double value, int32_t width);
CLOTH_RT_API(void, clothRtTextChar, text_char, ClothText *out, int32_t scalar);
CLOTH_RT_API(void, clothRtTextFromChars, text_from_chars, ClothText *out, const int32_t *scalars, size_t count);
CLOTH_RT_API(uint8_t, clothRtCharTest, char_test, int32_t scalar, int32_t test);
CLOTH_RT_API(int32_t, clothRtCharCase, char_case, int32_t value, uint8_t upper);
CLOTH_RT_API(void, clothRtTextCase, text_case, ClothText *out, const ClothText *value, uint8_t upper);
// Returns the previous setting. Indexed bytes must stay immutable until the outermost caller restores it.
CLOTH_RT_API(uint8_t, clothRtSetTextIndexing, set_text_indexing, uint8_t enabled);
CLOTH_RT_API(int32_t, clothRtTextAt, text_at, const ClothText *value, size_t index);
CLOTH_RT_API(void, clothRtTextSubstring, text_substring, ClothText *out, const ClothText *value, size_t start, size_t end);
CLOTH_RT_API(size_t, clothRtTextFind, text_find, const ClothText *value, const ClothText *search, uint8_t last);
CLOTH_RT_API(uint8_t, clothRtTextMatches, text_matches, const ClothText *value, const ClothText *search, int32_t end);
CLOTH_RT_API(void, clothRtTextAffix, text_affix, ClothText *out, const ClothText *value, const ClothText *search, int32_t end);
CLOTH_RT_API(void, clothRtTextTrim, text_trim, ClothText *out, const ClothText *value, int32_t ends);
CLOTH_RT_API(void, clothRtTextChars, text_chars, ClothArray *out, const ClothText *value);
CLOTH_RT_API(void, clothRtTextSplit, text_split, ClothArray *out, const ClothText *value, const ClothText *separator);
CLOTH_RT_API(void, clothRtTextSplitChar, text_split_char, ClothArray *out, const ClothText *value, int32_t separator);
// When there is no match, the result shares the input's storage.
CLOTH_RT_API(void, clothRtTextReplace, text_replace, ClothText *out, const ClothText *value, const ClothText *search, const ClothText *replacement,
             uint8_t first);

// Returns 1 for a directory, 0 for a missing or non-directory path, and -1 on other errors.
CLOTH_RT_API(int32_t, clothRtPathDirectoryStatus, path_directory_status, const ClothText *path);
CLOTH_RT_API(uint8_t, clothRtDirectoryOpen, directory_open, uint64_t handle, const ClothText *path);
// Fills an initially empty array with native entry names. On failure it is empty and the result is 0.
CLOTH_RT_API(uint8_t, clothRtDirectoryRead, directory_read, uint64_t handle, ClothArray *out);
CLOTH_RT_API(uint8_t, clothRtDirectoryClose, directory_close, uint64_t handle);
// Compatibility entry point for callers that predate owned directory searches.
CLOTH_RT_API(uint8_t, clothRtPathReadDirectory, path_read_directory, ClothArray *out, const ClothText *path);
CLOTH_RT_API(int32_t, clothRtFileOpen, file_open, uint64_t handle, const ClothText *path);
CLOTH_RT_API(int32_t, clothRtFileOpenWrite, file_open_write, uint64_t handle, const ClothText *path);
CLOTH_RT_API(int32_t, clothRtFileRead, file_read, uint64_t handle, size_t limit, ClothArray *bytes);
// A successful byte read can still end inside a UTF-8 sequence.
CLOTH_RT_API(int32_t, clothRtFileReadText, file_read_text, uint64_t handle, size_t limit, ClothText *out, uint8_t *valid);
CLOTH_RT_API(int32_t, clothRtFileWrite, file_write, uint64_t handle, const ClothArray *bytes);
CLOTH_RT_API(int32_t, clothRtFileSeek, file_seek, uint64_t handle, int64_t byteOffset);
CLOTH_RT_API(int32_t, clothRtFileClose, file_close, uint64_t handle);
CLOTH_RT_API(int32_t, clothRtFileCloseChecked, file_close_checked, uint64_t handle);

#ifdef __cplusplus
}
#endif
