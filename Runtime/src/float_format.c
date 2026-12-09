// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Builtins.rst

#include <runtime.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { DecimalBase = 1000000000, LimbDigits = 9 };

// The largest exact midpoint coefficient is less than 2^55 * 5^1076 (769 decimal digits).
typedef struct {
	uint32_t limbs[86];
	int      count;
} DecimalInteger;

static void multiply (DecimalInteger *number, uint32_t factor) {
	uint64_t carry = 0;
	for (int i = 0; i < number->count; ++i) {
		const uint64_t product = (uint64_t)number->limbs[i] * factor + carry;
		number->limbs[i]       = (uint32_t)(product % DecimalBase);
		carry                  = product / DecimalBase;
	}
	if (carry) number->limbs[number->count++] = (uint32_t)carry;
}

// Express coefficient * 2^exponent as an integer times 10^min(exponent, 0).
static void expand (DecimalInteger *number, uint64_t coefficient, int exponent) {
	number->count = 0;
	do {
		number->limbs[number->count++] = (uint32_t)(coefficient % DecimalBase);
		coefficient /= DecimalBase;
	} while (coefficient);

	const uint32_t base        = exponent < 0 ? 5 : 2;
	const int      chunk       = exponent < 0 ? 12 : 29;
	const uint32_t chunkFactor = exponent < 0 ? 244140625u : 536870912u; // 5^12 or 2^29, each fits in one limb.
	int            power       = exponent < 0 ? -exponent : exponent;
	for (; power >= chunk; power -= chunk) multiply(number, chunkFactor);
	uint32_t tail = 1;
	for (int i = 0; i < power; ++i) tail *= base;
	if (tail != 1) multiply(number, tail);
}

// Divide by 10^places. The caller requests at most 19 leading digits.
static uint64_t leadingDigits (const DecimalInteger *number, int places, bool *exact) {
	static const uint32_t powers[] = { 1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000 };
	const int             limb     = places / LimbDigits;
	const uint32_t        divisor  = powers[places % LimbDigits];
	const uint32_t        split    = limb < number->count ? number->limbs[limb] : 0;
	*exact                         = split % divisor == 0;
	for (int i = 0; *exact && i < limb && i < number->count; ++i) *exact = number->limbs[i] == 0;
	uint64_t high = 0;
	for (int i = number->count - 1; i > limb; --i) high = high * DecimalBase + number->limbs[i];
	return high * (DecimalBase / divisor) + split / divisor;
}

static uint64_t shortestDigits (uint64_t significand, int unitExponent, bool closerPredecessor, int *decimalExponent) {
	// The rounding interval ends halfway to each neighbour. A power of two above
	// the minimum normal has a closer predecessor. Ties go to an even significand.
	const int      scale     = unitExponent - 2;
	const bool     inclusive = (significand & 1) == 0;
	DecimalInteger number;
	expand(&number, 4 * significand + 2, scale);
	int length = (number.count - 1) * LimbDigits;
	for (uint32_t top = number.limbs[number.count - 1]; top; top /= 10) ++length;
	// Eighteen digits suffice even if the upper midpoint crosses a power of ten.
	int      places = length > 18 ? length - 18 : 0;
	bool     exact  = false;
	uint64_t upper  = leadingDigits(&number, places, &exact);
	if (exact && !inclusive) --upper;
	expand(&number, 4 * significand - (closerPredecessor ? 1 : 2), scale);
	uint64_t lower = leadingDigits(&number, places, &exact);
	if (!exact || !inclusive) ++lower;

	// Keep removing digits as long as the interval still contains a multiple of ten.
	while ((lower + 9) / 10 <= upper / 10) {
		lower = (lower + 9) / 10;
		upper /= 10;
		++places;
	}
	*decimalExponent = (scale < 0 ? scale : 0) + places;
	if (lower == upper) return lower;

	// Of the equally short candidates, take the nearest, breaking ties to even.
	expand(&number, 4 * significand, scale);
	uint64_t nearest = leadingDigits(&number, places ? places - 1 : 0, &exact);
	if (places) {
		const unsigned last = (unsigned)(nearest % 10);
		nearest /= 10;
		if (last > 5 || (last == 5 && (!exact || (nearest & 1)))) ++nearest;
	}
	if (nearest < lower) return lower;
	return nearest > upper ? upper : nearest;
}

static size_t writeDecimal (char *out, uint64_t significand, int exponent, int fixedLimit) {
	char  digits[20];
	char *first = digits + sizeof(digits);
	do {
		*--first = (char)('0' + significand % 10);
		significand /= 10;
	} while (significand);
	const int  count      = (int)(digits + sizeof(digits) - first);
	const int  order      = exponent + count - 1;
	const bool scientific = order < -4 || order >= fixedLimit;
	const int  point      = scientific ? 1 : order + 1;
	char      *p          = out;
	if (point <= 0) {
		*p++ = '0';
		*p++ = '.';
		memset(p, '0', (size_t)-point);
		p += -point;
		memcpy(p, first, (size_t)count);
		p += count;
	} else {
		for (int i = 0; i < point; ++i) *p++ = i < count ? first[i] : '0';
		if (point < count) {
			*p++ = '.';
			memcpy(p, first + point, (size_t)(count - point));
			p += count - point;
		}
	}
	if (scientific) {
		const int magnitude = order < 0 ? -order : order;
		*p++                = 'e';
		*p++                = order < 0 ? '-' : '+';
		if (magnitude >= 100) *p++ = (char)('0' + magnitude / 100);
		*p++ = (char)('0' + magnitude / 10 % 10);
		*p++ = (char)('0' + magnitude % 10);
	}
	return (size_t)(p - out);
}

static uint64_t narrowSignificand (uint64_t significand, int shift) {
	if (!shift) return significand;
	if (shift > 53) return 0;
	const uint64_t half = UINT64_C(1) << (shift - 1);
	return (significand + half - 1 + ((significand >> shift) & 1)) >> shift;
}

size_t clothRtFormatFloat (char *buffer, double value, int32_t width) {
	uint64_t bits = 0;
	memcpy(&bits, &value, sizeof(bits));
	char *out = buffer;
	if (bits >> 63) *out++ = '-';
	const int      biased   = (int)((bits >> 52) & 0x7ff);
	const uint64_t fraction = bits & ((UINT64_C(1) << 52) - 1);
	if (biased == 0x7ff) {
		memcpy(out, fraction ? "nan" : "inf", 3);
		return (size_t)(out - buffer) + 3;
	}
	// The ABI carries a double. Recover the significand and spacing at the source
	// width. Compiler-generated calls promote exactly; native callers may need rounding.
	const int fractionBits = width == 16 ? 10 : width == 32 ? 23 : 52;
	const int minNormal    = width == 16 ? -14 : width == 32 ? -126 : -1022;
	const int order        = biased ? biased - 1023 : -1022;
	int       unitExponent = (order < minNormal ? minNormal : order) - fractionBits;
	uint64_t  significand  = narrowSignificand(fraction | (biased ? UINT64_C(1) << 52 : 0), unitExponent - (order - 52));
	if (!significand) {
		*out = '0';
		return (size_t)(out - buffer) + 1;
	}
	if (significand == (UINT64_C(2) << fractionBits)) {
		significand >>= 1;
		++unitExponent;
	}
	if (unitExponent > 1 - minNormal - fractionBits) {
		memcpy(out, "inf", 3);
		return (size_t)(out - buffer) + 3;
	}
	const bool     closerPredecessor = unitExponent > minNormal - fractionBits && significand == (UINT64_C(1) << fractionBits);
	int            exponent          = 0;
	const uint64_t digits            = shortestDigits(significand, unitExponent, closerPredecessor, &exponent);
	return (size_t)(out - buffer) + writeDecimal(out, digits, exponent, width == 16 ? 5 : width == 32 ? 9 : 17);
}
