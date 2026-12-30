// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/backend/Text.rst

#pragma once

#include <limits.h>
#include <stddef.h>

// The checker and runtime scan the same length-delimited UTF-8 bytes.
typedef struct {
	char     conversion;
	int      width, precision;
	unsigned flags;
} ClothFormatSpec;

enum { ClothLeft = 1, ClothZero = 2, ClothPlus = 4, ClothSpace = 8, ClothAlternate = 16 };

static inline int clothFormatInteger (char c) {
	return c == 'i' || c == 'd' || c == 'u' || c == 'x' || c == 'X' || c == 'o' || c == 'b';
}

static inline int clothFormatFloat (char c) {
	return c == 'f' || c == 'F' || c == 'e' || c == 'E' || c == 'g' || c == 'G';
}

static inline int clothFormatDigits (const char *text, size_t length, size_t *i, int *value) {
	*value = 0;
	while (*i < length && text[*i] >= '0' && text[*i] <= '9') {
		const int digit = text[(*i)++] - '0';
		if (*value > (INT_MAX - digit) / 10) return 0;
		*value = *value * 10 + digit;
	}
	return 1;
}

// Start immediately after '%'. On success, end points just past the conversion.
static inline const char *clothReadFormatSpec (const char *text, size_t length, size_t *end, ClothFormatSpec *spec) {
	size_t i    = *end;
	spec->flags = 0;
	while (i < length) {
		const char     c    = text[i];
		const unsigned flag = c == '-' ? ClothLeft : c == '0' ? ClothZero : c == '+' ? ClothPlus : c == ' ' ? ClothSpace : c == '#' ? ClothAlternate : 0;
		if (!flag) break;
		spec->flags |= flag;
		++i;
	}
	if (!clothFormatDigits(text, length, &i, &spec->width)) return "format width is too large";
	spec->precision = -1;
	if (i < length && text[i] == '.') {
		++i;
		if (i == length || text[i] < '0' || text[i] > '9') return "expected decimal precision after '.'";
		if (!clothFormatDigits(text, length, &i, &spec->precision)) return "format precision is too large";
	}
	if (i == length) return "incomplete format specifier";
	spec->conversion = text[i++];
	const char c     = spec->conversion;
	if (c == '%' && i != *end + 1) return "a literal percent is written as %%";
	if (!clothFormatFloat(c) && !clothFormatInteger(c) && c != 's' && c != 'c' && c != '%') return "unknown format specifier";
	if ((c == 's' || c == 'c') && (spec->flags & ~ClothLeft)) return "only left alignment is valid for text";
	if (c == 'c' && spec->precision >= 0) return "a character field does not take a precision";
	if ((spec->flags & ClothAlternate) && (c == 'i' || c == 'd' || c == 'u')) return "decimal integers do not take a base prefix";
	*end = i;
	return NULL;
}
