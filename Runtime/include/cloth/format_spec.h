// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <limits.h>
#include <stddef.h>

// The checker and runtime scan the same length-delimited UTF-8 bytes.
typedef struct {
	char conversion;
	int  precision;
} ClothFormatSpec;

static inline int clothFormatInteger (char c) {
	return c == 'i' || c == 'd' || c == 'x' || c == 'X' || c == 'o' || c == 'b';
}

static inline int clothFormatFloat (char c) {
	return c == 'f' || c == 'F' || c == 'e' || c == 'E' || c == 'g' || c == 'G';
}

// Start immediately after '%'. On success, end points just past the conversion.
static inline const char *clothReadFormatSpec (const char *text, size_t length, size_t *end, ClothFormatSpec *spec) {
	size_t i = *end;
	spec->precision = -1;
	if (i < length && text[i] == '.') {
		++i;
		if (i == length || text[i] < '0' || text[i] > '9') return "expected decimal precision after '.'";
		spec->precision = 0;
		while (i < length && text[i] >= '0' && text[i] <= '9') {
			const int digit = text[i++] - '0';
			if (spec->precision > (INT_MAX - digit) / 10) return "format precision is too large";
			spec->precision = spec->precision * 10 + digit;
		}
	}
	if (i == length) return "incomplete format specifier";
	spec->conversion = text[i++];
	if (!clothFormatFloat(spec->conversion)) {
		if (spec->precision >= 0) return "precision requires a floating-point specifier";
		if (!clothFormatInteger(spec->conversion) && spec->conversion != 's' && spec->conversion != '%')
			return "unknown format specifier";
	}
	*end = i;
	return NULL;
}
