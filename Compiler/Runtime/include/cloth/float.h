// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/types/FloatingPoint.rst

#pragma once

#include <cloth/abi.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// All buffers use the target's integer byte order. Only the low width
// bits are significant, even when LLVM spills a partial byte.
enum ClothNumericKind { ClothBinary, ClothSigned, ClothUnsigned };

enum ClothFloatRelation { ClothLess = 1, ClothEqual = 2, ClothGreater = 4, ClothUnordered = 8 };

CLOTH_RT_API(void, clothRtFloatBinary, float_binary, void *out, const void *left, const void *right, uint32_t width, int32_t op);
CLOTH_RT_API(void, clothRtFloatPower, float_power, void *out, const void *base, const void *exponent, uint32_t width);
CLOTH_RT_API(int32_t, clothRtFloatCompare, float_compare, const void *left, const void *right, uint32_t width);
CLOTH_RT_API(void, clothRtFloatCast, float_cast, void *out, uint32_t width, int32_t kind, const void *input, uint32_t sourceWidth, int32_t sourceKind);
CLOTH_RT_API(void, clothRtFloatCheck, float_check, const void *value, uint32_t width, int32_t step);

// The compiler uses the same conversion code for literals and checked casts.
void clothFloatParse (void *out, uint32_t width, const char *text);
void clothFloatLimit (void *out, uint32_t width, bool negative);
bool clothFloatFinite (const void *value, uint32_t width);
bool clothFloatTruncate (void *out, uint32_t width, bool isSigned, const void *value, uint32_t sourceWidth);
bool clothFloatIntegerPower (void *out, const void *base, const void *exponent, uint32_t width);

// Order is the base-ten exponent of the first digit. A zero conversion
// selects the shortest round-tripping decimal.
typedef struct {
	char   *digits;
	int64_t order;
	int     fixedLimit;
	bool    negative, special;
} ClothFloatDigits;

// The writer borrows the digits during write(). For a large exact
// integer, reserve() supplies space in the writer's own final result.
typedef struct {
	void (*write)(void *context, ClothFloatDigits value);
	char *(*reserve)(void *context, size_t capacity);
} ClothFloatWriter;
void clothFloatWriteDecimal (const void *value, uint32_t width, char conversion, int precision, ClothFloatWriter writer, void *context);

// This form returns owned digits. The caller releases them with free().
ClothFloatDigits clothFloatDecimal (const void *value, uint32_t width, char conversion, int precision);

#ifdef __cplusplus
}
#endif
