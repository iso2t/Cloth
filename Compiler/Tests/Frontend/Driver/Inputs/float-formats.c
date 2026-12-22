// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/float.h>
#include <cloth/text.h>

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// The four-bit finite magnitudes, including the single subnormal.
static double tiny (unsigned bits) {
	static const double values[8] = { 0, 0.5, 1, 1.5, 2, 3, INFINITY, NAN };
	return (bits & 8) ? -values[bits & 7] : values[bits & 7];
}

static void checkTiny (uint8_t left, uint8_t right) {
	double a = tiny(left), b = tiny(right);
	int    relation = a < b ? ClothLess : a > b ? ClothGreater : a == b ? ClothEqual : ClothUnordered;
	assert(clothRtFloatCompare(&left, &right, 4) == relation);
	const double expected[] = { a + b, a - b, a * b, a / b, fmod(a, b) };
	for (int op = 0; op < 5; ++op) {
		uint8_t bits;
		clothRtFloatBinary(&bits, &left, &right, 4, "+-*/%"[op]);
		double x = expected[op];
		if (isnan(x)) {
			assert(isnan(tiny(bits)));
			continue;
		}
		unsigned nearest = 6;
		if (fabs(x) < 3.5) {
			nearest = 0;
			for (unsigned i = 1; i < 6; ++i) {
				double d    = fabs(fabs(x) - tiny(i));
				double best = fabs(fabs(x) - tiny(nearest));
				if (d < best || (d == best && !(i & 1))) nearest = i;
			}
		}
		assert(bits == (nearest | (signbit(x) ? 8 : 0)));
	}
}

static void check14 (uint16_t bits) {
	unsigned exponent = (bits >> 8) & 31;
	unsigned fraction = bits & 255;
	double   value;
	clothRtFloatCast(&value, 64, ClothBinary, &bits, 14, ClothBinary);
	if (exponent == 31 && fraction) {
		assert(isnan(value));
		return;
	}
	assert(!!signbit(value) == !!(bits & 8192));
	if (exponent == 31)
		assert(isinf(value));
	else {
		double expected = ldexp((exponent ? 256 : 0) + fraction, (exponent ? (int)exponent : 1) - 23);
		assert(fabs(value) == expected);
		char text[40];
		snprintf(text, sizeof text, "%.22f", value);
		uint16_t parsed;
		clothFloatParse(&parsed, 14, text);
		assert(parsed == bits);
		ClothText shortest;
		clothRtTextFloatBits(&shortest, NULL, 0, NULL, &bits, 14);
		assert(shortest.length < sizeof text);
		memcpy(text, shortest.data, shortest.length);
		text[shortest.length] = 0;
		clothTextRelease(&shortest);
		clothFloatParse(&parsed, 14, text);
		assert(parsed == bits);
	}
	uint16_t converted;
	clothRtFloatCast(&converted, 14, ClothBinary, &value, 64, ClothBinary);
	assert(converted == bits);
}

int main (void) {
	for (unsigned i = 0; i < 16; ++i)
		for (unsigned j = 0; j < 16; ++j) checkTiny(i, j);
	for (unsigned bits = 0; bits < 16384; ++bits) check14(bits);
}
