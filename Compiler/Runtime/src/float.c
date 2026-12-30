// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/types/FloatingPoint.rst
// See Documentation/internals/backend/Numbers.rst

#include <cloth/float.h>

#include <runtime.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	uint32_t width, fraction;
	int64_t  bias;
} Format;

static Format format (uint32_t width) {
	if (width < 4 || width > 65536) clothRtError("invalid floating-point width");
	uint32_t exponent;
	if (width <= 16)
		exponent = 2 + (width - 4 + 3) / 4;
	else if (width <= 32)
		exponent = 5 + (3 * (width - 16) + 15) / 16;
	else if (width <= 64)
		exponent = 8 + (3 * (width - 32) + 31) / 32;
	else {
		uint32_t base = 64;
		exponent      = 11;
		while (width > 2 * base) {
			base *= 2;
			exponent += 4;
		}
		exponent += (4 * (width - base) + base - 1) / base;
	}
	return (Format){ width, width - exponent - 1, (INT64_C(1) << (exponent - 1)) - 1 };
}

// Unsigned significands use little-endian limbs. Each operation borrows
// its destination and returns the significant prefix, empty for zero.
typedef struct {
	uint32_t *words;
	size_t    count;
} Magnitude;

// Validate integer widths too, before sizing any stack storage for a cast.
static size_t wordCount (uint32_t width) {
	if (!width || width > 65536) clothRtError("invalid numeric width");
	return (width + 31) / 32;
}

static Magnitude trim (Magnitude a) {
	while (a.count && !a.words[a.count - 1]) --a.count;
	return a;
}

static uint32_t limb (Magnitude a, size_t i) {
	return i < a.count ? a.words[i] : 0;
}

static bool bit (Magnitude a, size_t index) {
	return (limb(a, index / 32) >> (index % 32)) & 1;
}

static int64_t length (Magnitude a) {
	if (!a.count) return 0;
	int64_t n = (int64_t)(a.count - 1) * 32;
	for (uint32_t top = a.words[a.count - 1]; top; top >>= 1) ++n;
	return n;
}

static bool lowBits (Magnitude a, int64_t count) {
	if (count <= 0) return false;
	if (count >= length(a)) return a.count != 0;
	size_t whole = (size_t)count / 32;
	for (size_t i = 0; i < whole; ++i)
		if (a.words[i]) return true;
	return a.words[whole] & ((UINT32_C(1) << (count % 32)) - 1);
}

static int order (Magnitude a, Magnitude b) {
	if (a.count != b.count) return a.count < b.count ? -1 : 1;
	for (size_t i = a.count; i-- > 0;)
		if (a.words[i] != b.words[i]) return a.words[i] < b.words[i] ? -1 : 1;
	return 0;
}

static size_t shiftedCount (Magnitude a, int64_t amount) {
	if (!a.count) return 0;
	const int64_t current = length(a);
	if (amount > 0 && current > INT64_MAX - amount) clothRtError("floating-point shift exceeds addressable storage");
	const int64_t bits = current + amount;
	if (bits <= 0) return 0;
	const int64_t count = bits / 32 + (bits % 32 != 0);
	if (count > (int64_t)((size_t)PTRDIFF_MAX / sizeof(uint32_t))) clothRtError("floating-point shift exceeds addressable storage");
	return (size_t)count;
}

// Traverse away from the overwritten words so shifts can reuse the input.
static Magnitude shiftInto (Magnitude dst, Magnitude a, int64_t amount) {
	size_t count = shiftedCount(a, amount);
	if (count > dst.count) clothRtError("floating-point shift exceeds scratch storage");
	if (!count) return (Magnitude){ dst.words, 0 };
	if (!amount) {
		if (dst.words != a.words) memcpy(dst.words, a.words, count * sizeof(uint32_t));
		return (Magnitude){ dst.words, count };
	}
	size_t   whole = (size_t)((amount < 0 ? -amount : amount) / 32);
	unsigned bits  = (unsigned)((amount < 0 ? -amount : amount) % 32);
	if (amount < 0) {
		for (size_t i = 0; i < count; ++i) {
			uint32_t word = a.words[i + whole] >> bits;
			if (bits) word |= limb(a, i + whole + 1) << (32 - bits);
			dst.words[i] = word;
		}
	} else {
		for (size_t i = count; i-- > whole;) {
			size_t   j    = i - whole;
			uint32_t word = limb(a, j) << bits;
			if (bits && j) word |= a.words[j - 1] >> (32 - bits);
			dst.words[i] = word;
		}
		if (whole) memset(dst.words, 0, whole * sizeof(uint32_t));
	}
	return (Magnitude){ dst.words, count };
}

static Magnitude combineInto (Magnitude dst, Magnitude a, Magnitude b, bool subtract) {
	size_t count = (a.count > b.count ? a.count : b.count) + 1;
	if (count > dst.count) clothRtError("floating-point sum exceeds scratch storage");
	uint64_t carry = subtract;
	for (size_t i = 0; i < count; ++i) {
		carry += (uint64_t)limb(a, i) + (subtract ? ~limb(b, i) : limb(b, i));
		dst.words[i] = (uint32_t)carry;
		carry >>= 32;
	}
	return trim((Magnitude){ dst.words, count });
}

static Magnitude incrementInto (Magnitude dst, Magnitude a) {
	uint32_t one = 1;
	return combineInto(dst, a, (Magnitude){ &one, 1 }, false);
}

static bool littleEndian (void) {
	const uint32_t one = 1;
	return *(const unsigned char *)&one;
}

static void reverseWords (Magnitude a) {
	if (littleEndian()) return;
	for (size_t i = 0; i < a.count / 2; ++i) {
		uint32_t word            = a.words[i];
		a.words[i]               = a.words[a.count - 1 - i];
		a.words[a.count - 1 - i] = word;
	}
}

// The integer runtime uses disjoint native-order operands and output.
// Division overwrites the dividend. Multiplication and remainder return
// the third buffer, which can feed the next operation as an input.
typedef struct {
	uint32_t *left, *right, *result;
	size_t    capacity;
} WordBuffers;

static size_t calculationSize (Magnitude a, Magnitude b, char op) {
	return op == '*' ? a.count + b.count : (a.count > b.count ? a.count : b.count);
}

static void prepare (Magnitude dst, Magnitude a) {
	if (dst.words != a.words) memcpy(dst.words, a.words, a.count * sizeof(uint32_t));
	memset(dst.words + a.count, 0, (dst.count - a.count) * sizeof(uint32_t));
	reverseWords(dst);
}

static Magnitude calculateInto (WordBuffers work, Magnitude a, Magnitude b, char op, bool *inexact) {
	if (!a.count || !b.count) return (Magnitude){ 0 };
	size_t n = calculationSize(a, b, op);
	if (n > work.capacity) clothRtError("floating-point operation exceeds scratch storage");
	Magnitude x = { work.left, n }, y = { work.right, n }, result = { work.result, n };
	prepare(x, a);
	prepare(y, b);
	if (op == '*')
		clothMultiplyWords(result.words, x.words, y.words, n);
	else {
		clothDivideWords(x.words, y.words, result.words, n, 0);
		if (op == '/') {
			*inexact = trim(result).count != 0;
			result   = x;
		}
	}
	reverseWords(result);
	return trim(result);
}

static Magnitude readBits (uint32_t *words, const void *data, uint32_t width) {
	const unsigned char *bytes  = data;
	size_t               size   = (width + 7) / 8;
	Magnitude            result = { words, wordCount(width) };
	if (littleEndian()) {
		words[result.count - 1] = 0;
		memcpy(words, bytes, size);
	} else {
		memset(words, 0, result.count * sizeof(*words));
		for (size_t i = 0; i < size; ++i) words[i / 4] |= (uint32_t)bytes[size - 1 - i] << (8 * (i % 4));
	}
	if (width % 32) result.words[result.count - 1] &= (UINT32_C(1) << (width % 32)) - 1;
	return trim(result);
}

static void writeBits (void *out, uint32_t width, Magnitude value) {
	unsigned char *bytes = out;
	size_t         size  = (width + 7) / 8;
	if (littleEndian()) {
		size_t used = value.count * sizeof(uint32_t);
		if (used > size) used = size;
		if (used) memcpy(bytes, value.words, used);
		if (used < size) memset(bytes + used, 0, size - used);
	} else {
		for (size_t i = 0; i < size; ++i) bytes[size - 1 - i] = (unsigned char)(limb(value, i / 4) >> (8 * (i % 4)));
	}
	if (width % 8) bytes[littleEndian() ? size - 1 : 0] &= (1u << (width % 8)) - 1;
}

typedef enum { Finite, Infinity, NotNumber } Special;

typedef struct {
	Magnitude significand;
	int64_t   scale; // value = (-1)^negative * significand * 2^scale
	bool      negative;
	Special   kind;
} Number;

static Number unpack (uint32_t *words, const void *data, Format f) {
	Magnitude raw      = readBits(words, data, f.width);
	bool      negative = bit(raw, f.width - 1);
	int64_t   exponent = 0;
	for (uint32_t i = f.width - 1; i-- > f.fraction;) exponent = 2 * exponent + bit(raw, i);
	raw.count = f.fraction / 32 + 1;
	raw.words[raw.count - 1] &= (UINT32_C(1) << (f.fraction % 32)) - 1;
	Special kind = Finite;
	if (exponent == 2 * f.bias + 1)
		kind = trim(raw).count ? NotNumber : Infinity;
	else if (exponent)
		raw.words[f.fraction / 32] |= UINT32_C(1) << (f.fraction % 32);
	return (Number){ trim(raw), (exponent ? exponent : 1) - f.bias - f.fraction, negative, kind };
}

static bool zero (Number x) {
	return x.kind == Finite && !x.significand.count;
}

// Reuse the rounded significand's storage for the final encoding.
static void encode (void *out, Format f, bool negative, int64_t exponent, uint32_t *words) {
	size_t count = wordCount(f.width);
	size_t start = (f.fraction + 31) / 32;
	memset(words + start, 0, (count - start) * sizeof(*words));
	if (f.fraction % 32) words[f.fraction / 32] &= (UINT32_C(1) << (f.fraction % 32)) - 1;
	for (uint32_t i = f.fraction; exponent; ++i, exponent >>= 1) words[i / 32] |= (uint32_t)(exponent & 1) << (i % 32);
	if (negative) words[(f.width - 1) / 32] |= UINT32_C(1) << ((f.width - 1) % 32);
	writeBits(out, f.width, (Magnitude){ words, count });
}

static void special (void *out, Format f, bool negative, Special kind) {
	uint32_t words[wordCount(f.width)];
	memset(words, 0, sizeof(words));
	if (kind == NotNumber) words[(f.fraction - 1) / 32] = UINT32_C(1) << ((f.fraction - 1) % 32);
	encode(out, f, negative, kind == Finite ? 0 : 2 * f.bias + 1, words);
}

// Choose the final spacing before rounding. A carry can promote the
// largest subnormal or overflow the largest finite exponent. At an exact
// midpoint, tail says whether the magnitude is just above (+1), just
// below (-1), or exactly equal to the stored value (0, ties to even).
static void pack (void *out, Format f, Number x, int tail) {
	if (x.kind != Finite || zero(x)) {
		special(out, f, x.negative, x.kind);
		return;
	}
	int64_t high = x.scale + length(x.significand) - 1;
	if (high > f.bias) {
		special(out, f, x.negative, Infinity);
		return;
	}
	if (high < 1 - f.bias) high = 1 - f.bias;
	int64_t drop = high - f.fraction - x.scale;
	// One spare limb holds a carry from rounding. The encoded result
	// always fits in the destination width, even when it overflows.
	size_t    n = wordCount(f.width);
	uint32_t  words[n + 1];
	Magnitude dst     = { words, n + 1 };
	Magnitude rounded = shiftInto(dst, x.significand, -drop);
	if (drop > 0 && drop <= length(x.significand) && bit(x.significand, (size_t)drop - 1) &&
	    (tail > 0 || lowBits(x.significand, drop - 1) || (!tail && bit(rounded, 0))))
		rounded = incrementInto(dst, rounded);
	if (length(rounded) > f.fraction + 1) {
		++high;
		rounded = shiftInto(dst, rounded, -1);
	}
	if (rounded.count < n) memset(words + rounded.count, 0, (n - rounded.count) * sizeof(*words));
	encode(out, f, x.negative, bit(rounded, f.fraction) ? high + f.bias : 0, words);
}

void clothFloatLimit (void *out, uint32_t width, bool negative) {
	Format   f = format(width);
	uint32_t words[wordCount(width)];
	memset(words, 255, sizeof(words));
	encode(out, f, negative, 2 * f.bias, words);
}

bool clothFloatFinite (const void *value, uint32_t width) {
	uint32_t words[wordCount(width)];
	return unpack(words, value, format(width)).kind == Finite;
}

void clothRtFloatCheck (const void *value, uint32_t width, int32_t step) {
	if (clothFloatFinite(value, width)) return;
	if (step) clothRtNonFiniteRangeStep();
	clothRtNonFiniteRangeEndpoint();
}

int32_t clothRtFloatCompare (const void *left, const void *right, uint32_t width) {
	Format   f = format(width);
	size_t   n = wordCount(width);
	uint32_t x[n], y[n];
	Number   a = unpack(x, left, f), b = unpack(y, right, f);
	int      result = ClothUnordered;
	if (a.kind != NotNumber && b.kind != NotNumber) {
		int cmp;
		if (zero(a) && zero(b))
			cmp = 0;
		else if (a.negative != b.negative)
			cmp = 1;
		else if (a.kind != b.kind)
			cmp = a.kind == Infinity ? 1 : -1;
		else if (a.scale != b.scale)
			cmp = a.scale < b.scale ? -1 : 1;
		else
			cmp = order(a.significand, b.significand);
		if (a.negative) cmp = -cmp;
		result = cmp < 0 ? ClothLess : cmp > 0 ? ClothGreater : ClothEqual;
	}
	return result;
}

static void add (void *out, Format f, Number a, Number b, size_t capacity) {
	if (a.scale < b.scale || (a.scale == b.scale && order(a.significand, b.significand) < 0)) {
		Number temp = a;
		a           = b;
		b           = temp;
	}
	// Even just below a power of two, a smaller addend this far away
	// cannot reach the nearest midpoint. Never allocate across the gap.
	int64_t gap = a.scale - b.scale;
	if (gap > f.fraction + 2) {
		pack(out, f, a, false);
		return;
	}
	// Align the larger operand in place, then overwrite it with the sum.
	Magnitude dst     = { a.significand.words, capacity };
	Magnitude aligned = shiftInto(dst, a.significand, gap);
	Magnitude sum     = combineInto(dst, aligned, b.significand, a.negative != b.negative);
	pack(out, f, (Number){ sum, b.scale, a.negative && (sum.count || b.negative), Finite }, false);
}

// Generate at least one extra quotient bit. Any nonzero remainder
// distinguishes a value just above a midpoint from an exact tie.
static int64_t quotientShift (Number a, Number b, int64_t precision) {
	int64_t extra = precision + 1 + length(b.significand) - length(a.significand);
	return extra > 0 ? extra : 0;
}

static Number quotient (WordBuffers work, Number a, Number b, int64_t extra, bool *sticky) {
	Magnitude numerator = shiftInto((Magnitude){ work.left, work.capacity }, a.significand, extra);
	Magnitude result    = calculateInto(work, numerator, b.significand, '/', sticky);
	return (Number){ result, a.scale - b.scale - extra, a.negative != b.negative, Finite };
}

// Reuse the product buffers for division. Only the reduced value has
// to survive the next call, and it fits in the original operand width.
static Magnitude reduce (WordBuffers work, uint32_t *dst, Magnitude value, Magnitude divisor) {
	Magnitude result = calculateInto(work, value, divisor, '%', NULL);
	if (result.count) memcpy(dst, result.words, result.count * sizeof(*dst));
	return (Magnitude){ dst, result.count };
}

static Magnitude productMod (WordBuffers work, Magnitude a, Magnitude b, Magnitude divisor) {
	return reduce(work, a.words, calculateInto(work, a, b, '*', NULL), divisor);
}

static void remainderValue (void *out, Format f, Number a, Number b) {
	if (a.scale < b.scale) {
		pack(out, f, a, false);
		return;
	}
	// The divisor, residue and factor must survive each modular product.
	size_t      n = wordCount(f.width);
	uint32_t    buffers[3][2 * n];
	WordBuffers work   = { buffers[0], buffers[1], buffers[2], 2 * n };
	int64_t     gap    = a.scale - b.scale;
	Magnitude   result = reduce(work, a.significand.words, a.significand, b.significand);
	uint32_t    words[n];
	Magnitude   factor = { words, 1 };
	factor.words[0]    = 2;
	while (gap && result.count) {
		if (gap & 1) result = productMod(work, result, factor, b.significand);
		gap >>= 1;
		if (gap) factor = productMod(work, factor, factor, b.significand);
	}
	pack(out, f, (Number){ result, b.scale, a.negative, Finite }, false);
}

void clothRtFloatBinary (void *out, const void *left, const void *right, uint32_t width, int32_t op) {
	Format f = format(width);
	size_t n = wordCount(width);
	// Reuse the unpacked operands for alignment, multiplication and
	// division. Two widths cover a product or a shifted dividend with
	// its guard bit. Addition needs a spare carry limb.
	bool     addOrSubtract = op == '+' || op == '-';
	size_t   capacity      = op == '%' ? n : 2 * n + addOrSubtract;
	uint32_t x[capacity], y[capacity];
	Number   a = unpack(x, left, f), b = unpack(y, right, f);
	if (a.kind == NotNumber || b.kind == NotNumber) {
		special(out, f, false, NotNumber);
		return;
	}
	if (addOrSubtract) {
		if (op == '-') b.negative = !b.negative;
		if (a.kind == Infinity && b.kind == Infinity && a.negative != b.negative)
			special(out, f, false, NotNumber);
		else if (a.kind == Infinity || b.kind == Infinity)
			special(out, f, a.kind == Infinity ? a.negative : b.negative, Infinity);
		else
			add(out, f, a, b, capacity);
		return;
	}
	if (op == '%') {
		if (a.kind == Infinity || zero(b))
			special(out, f, false, NotNumber);
		else if (b.kind == Infinity || zero(a))
			pack(out, f, a, false);
		else
			remainderValue(out, f, a, b);
		return;
	}
	uint32_t    result[capacity];
	WordBuffers work     = { x, y, result, capacity };
	bool        negative = a.negative != b.negative;
	if (op == '*') {
		if (a.kind == Infinity || b.kind == Infinity)
			special(out, f, negative, zero(a) || zero(b) ? NotNumber : Infinity);
		else {
			Magnitude product = calculateInto(work, a.significand, b.significand, '*', NULL);
			pack(out, f, (Number){ product, a.scale + b.scale, negative, Finite }, false);
		}
	} else if (op == '/') {
		if ((zero(a) && zero(b)) || (a.kind == Infinity && b.kind == Infinity))
			special(out, f, false, NotNumber);
		else if (a.kind == Infinity || zero(b))
			special(out, f, negative, Infinity);
		else if (b.kind == Infinity || zero(a))
			special(out, f, negative, Finite);
		else {
			bool   sticky = false;
			Number ratio  = quotient(work, a, b, quotientShift(a, b, f.fraction + 1), &sticky);
			pack(out, f, ratio, sticky);
		}
	} else
		clothRtError("invalid floating-point operation");
}

// Read the bits of an integral exponent directly. Its binary point can
// lie far beyond the significand, so never materialize the integer.
bool clothFloatIntegerPower (void *out, const void *base, const void *exponent, uint32_t width) {
	uint32_t words[wordCount(width)];
	Number   x = unpack(words, exponent, format(width));
	if (x.kind != Finite || lowBits(x.significand, -x.scale)) return false;
	size_t         bytes = (width + 7) / 8;
	unsigned char  scratch[2 * bytes];
	unsigned char *factor = scratch, *square = scratch + bytes;
	uint32_t       one = 1;
	memcpy(factor, base, bytes);
	clothRtFloatCast(out, width, ClothBinary, &one, 32, ClothUnsigned);
	if (x.negative) clothRtFloatBinary(factor, out, factor, width, '/');
	int64_t end = length(x.significand) + x.scale;
	for (int64_t i = 0; i < end; ++i) {
		if (i >= x.scale && bit(x.significand, (size_t)(i - x.scale))) clothRtFloatBinary(out, out, factor, width, '*');
		if (i + 1 == end) break;
		clothRtFloatBinary(square, factor, factor, width, '*');
		// A set bit remains. Once squaring gives the same zero, one,
		// infinity or NaN, one multiplication covers all remaining bits.
		if (!memcmp(square, factor, bytes)) {
			clothRtFloatBinary(out, out, square, width, '*');
			break;
		}
		unsigned char *previous = factor;
		factor                  = square;
		square                  = previous;
	}
	return true;
}

static Magnitude negateInteger (Magnitude a, uint32_t width) {
	Magnitude result = { a.words, wordCount(width) };
	uint64_t  carry  = 1;
	for (size_t i = 0; i < result.count; ++i) {
		carry += ~limb(a, i);
		result.words[i] = (uint32_t)carry;
		carry >>= 32;
	}
	if (width % 32) result.words[result.count - 1] &= (UINT32_C(1) << (width % 32)) - 1;
	return trim(result);
}

bool clothFloatTruncate (void *out, uint32_t width, bool isSigned, const void *value, uint32_t sourceWidth) {
	size_t   source = wordCount(sourceWidth), target = wordCount(width);
	uint32_t words[source > target ? source : target];
	Number   x    = unpack(words, value, format(sourceWidth));
	int64_t  bits = zero(x) ? 0 : length(x.significand) + x.scale;
	bool     fits = x.kind == Finite && bits <= width;
	if (fits) {
		Magnitude integer = shiftInto((Magnitude){ words, target }, x.significand, x.scale);
		if (!isSigned)
			fits = !x.negative || !integer.count;
		else if (bits == width)
			fits = x.negative && !lowBits(integer, width - 1);
		if (fits) {
			if (x.negative) integer = negateInteger(integer, width);
			writeBits(out, width, integer);
		}
	}
	return fits;
}

void clothRtFloatCast (void *out, uint32_t width, int32_t kind, const void *input, uint32_t sourceWidth, int32_t sourceKind) {
	if (kind != ClothBinary) {
		if (!clothFloatTruncate(out, width, kind == ClothSigned, input, sourceWidth)) clothRtInvalidFloatToInteger();
		return;
	}
	uint32_t words[wordCount(sourceWidth)];
	Number   x = { 0 };
	if (sourceKind == ClothBinary)
		x = unpack(words, input, format(sourceWidth));
	else {
		x.significand = readBits(words, input, sourceWidth);
		if (sourceKind == ClothSigned && bit(x.significand, sourceWidth - 1)) {
			x.negative    = true;
			x.significand = negateInteger(x.significand, sourceWidth);
		}
	}
	pack(out, format(width), x, false);
}

// A conversion borrows three disjoint word buffers. Squaring needs twice
// the working precision, plus room for a carry and the next factor of five.
// Never size the stack directly from an exponent, literal or field width.
enum {
	MaxDecimalWords = 16384,
	MaxDecimalBits  = 32 * MaxDecimalWords,
	MaxPrefixDigits = (MaxDecimalWords - 2) * 8,
	// Nine digits always fit one word. Ten per word bound the text output.
	ExpandAfter      = MaxDecimalWords * 9,
	MaxDecimalDigits = MaxDecimalWords * 10
};

static size_t decimalCapacity (int64_t precision) {
	size_t n = 2 * (size_t)((precision + 31) / 32) + 4;
	return n < MaxDecimalWords ? n : MaxDecimalWords;
}

static int64_t refine (int64_t precision) {
	if (precision >= MaxDecimalBits) clothRtError("decimal conversion exceeds scratch storage");
	return precision * 2;
}

static void boundPrecision (Magnitude dst, Number *x, int64_t precision, bool up) {
	int64_t drop = length(x->significand) - precision;
	if (drop <= 0) return;
	bool increase  = up && lowBits(x->significand, drop);
	x->significand = shiftInto(dst, x->significand, -drop);
	if (increase) x->significand = incrementInto(dst, x->significand);
	x->scale += drop;
}

// The power lives in work.result. calculateInto copies both operands
// before overwriting it, even when squaring or using the power as divisor.
static Number powerOfFive (WordBuffers work, int64_t exponent, int64_t precision, bool up) {
	uint32_t five   = 5;
	Number   result = { { work.result, 1 }, 0, false, Finite };
	work.result[0]  = 1;
	int64_t mask    = 1;
	while (mask <= exponent / 2) mask *= 2;
	for (; mask; mask >>= 1) {
		result.significand = calculateInto(work, result.significand, result.significand, '*', NULL);
		result.scale *= 2;
		if (exponent & mask) result.significand = calculateInto(work, result.significand, (Magnitude){ &five, 1 }, '*', NULL);
		boundPrecision((Magnitude){ work.result, work.capacity }, &result, precision, up);
	}
	return result;
}

static void decimalBound (WordBuffers work, void *out, Format f, Number digits, Number power, int tail) {
	bool   sticky = false;
	Number x      = digits;
	if (digits.scale < 0) {
		int64_t extra = quotientShift(digits, power, f.fraction + 1);
		x             = quotient(work, digits, power, extra, &sticky);
	} else {
		x.significand = calculateInto(work, digits.significand, power.significand, '*', NULL);
		x.scale += power.scale;
	}
	pack(out, f, x, sticky ? 1 : tail);
}

static void parseDigits (void *out, Format f, Number x, int tail) {
	if (!x.scale) {
		pack(out, f, x, tail);
		return;
	}
	if (x.scale > f.bias + 1 || -x.scale > f.bias + f.fraction + length(x.significand)) {
		special(out, f, x.negative, x.scale > 0 ? Infinity : Finite);
		return;
	}

	int64_t       power     = x.scale < 0 ? -x.scale : x.scale;
	int64_t       precision = f.width + length(x.significand) + 64;
	unsigned char other[(f.width + 7) / 8];
	for (;; precision = refine(precision)) {
		size_t      n = decimalCapacity(precision);
		uint32_t    storage[3][n];
		WordBuffers work  = { storage[0], storage[1], storage[2], n };
		Number      lower = powerOfFive(work, power, precision, false);
		decimalBound(work, out, f, x, lower, tail);
		if (!lower.scale) return;
		Number upper = powerOfFive(work, power, precision, true);
		decimalBound(work, other, f, x, upper, tail);
		if (!memcmp(out, other, sizeof(other))) return;
	}
}

// Long literals often need only a prefix. Both endpoints of the interval
// must round to the same bits before the unread suffix can be discarded.
static bool parsePrefix (void *out, Format f, const char *text, size_t count, int64_t scale, bool negative, bool more) {
	// Eight decimal digits always fit in one limb. Leave space for a carry.
	uint32_t words[count / 8 + 2];
	Number   x = { { words, 0 }, scale, negative, Finite };
	while (count) {
		if (*text != '.') {
			uint64_t carry = (unsigned)(*text - '0');
			for (size_t i = 0; i < x.significand.count; ++i) {
				carry += (uint64_t)words[i] * 10;
				words[i] = (uint32_t)carry;
				carry >>= 32;
			}
			if (carry) words[x.significand.count++] = (uint32_t)carry;
			--count;
		}
		++text;
	}
	// Trailing zeroes were stripped, so a remaining suffix places the
	// exact magnitude strictly between the prefix and its successor.
	parseDigits(out, f, x, more ? 1 : 0);
	if (!more) return true;
	unsigned char other[(f.width + 7) / 8];
	x.significand = incrementInto((Magnitude){ words, sizeof(words) / sizeof(*words) }, x.significand);
	parseDigits(other, f, x, -1);
	return !memcmp(out, other, sizeof(other));
}

void clothFloatParse (void *out, uint32_t width, const char *text) {
	Format f        = format(width);
	bool   negative = *text == '-';
	if (negative) ++text;
	const char *first = NULL;
	size_t      count = 0, zeros = 0;
	int64_t     scale = 0;
	bool        point = false;
	while (*text && *text != 'e' && *text != 'E') {
		if (*text == '.')
			point = true;
		else {
			if (point) --scale;
			if (!first && *text != '0') first = text;
			if (first) {
				++count;
				zeros = *text == '0' ? zeros + 1 : 0;
			}
		}
		++text;
	}
	if (!first) {
		special(out, f, negative, Finite);
		return;
	}
	if (*text) {
		++text;
		bool minus = *text == '-';
		if (minus || *text == '+') ++text;
		int64_t exponent = 0;
		while (*text && exponent < (INT64_C(1) << 53)) exponent = exponent * 10 + (*text++ - '0');
		scale += minus ? -exponent : exponent;
	}
	count -= zeros;
	scale += (int64_t)zeros;
	for (size_t limit = width / 3 + 32;; limit *= 2) {
		if (limit > MaxPrefixDigits) limit = MaxPrefixDigits;
		size_t used = count < limit ? count : limit;
		if (parsePrefix(out, f, first, used, scale + (int64_t)(count - used), negative, used < count)) return;
		if (limit == MaxPrefixDigits) clothRtError("decimal literal exceeds scratch storage");
	}
}

// Decimal output needs the leading digits, plus whether the discarded
// tail was nonzero. Scale by a power of ten without expanding a large
// binary exponent. The same directed bounds used by the parser apply.
typedef struct {
	char  *text;
	size_t count;
	bool   tail;
} Decimal;

static Magnitude scaledFloor (WordBuffers work, Number x, int64_t places, Number five, bool *tail) {
	int64_t shiftBy = x.scale + places;
	if (places >= 0) {
		shiftBy += five.scale;
		Magnitude product = calculateInto(work, x.significand, five.significand, '*', NULL);
		*tail             = lowBits(product, -shiftBy);
		return shiftInto((Magnitude){ work.result, work.capacity }, product, shiftBy);
	}
	shiftBy -= five.scale;
	Magnitude numerator = shiftInto((Magnitude){ work.left, work.capacity }, x.significand, shiftBy);
	Magnitude integer   = calculateInto(work, numerator, five.significand, '/', tail);
	*tail |= lowBits(x.significand, -shiftBy);
	return integer;
}

// Consume base-2^32 words from the front and write digits from the back.
// For large integers both regions share the result's unaligned bytes.
static Decimal decimalDigits (char *text, size_t capacity, void *words, size_t count, bool tail) {
	unsigned char *data = words;
	size_t         pos  = capacity;
	do {
		uint64_t remainder = 0;
		for (size_t i = count; i-- > 0;) {
			uint32_t part;
			memcpy(&part, data + i * sizeof(part), sizeof(part));
			uint64_t word = (remainder << 32) | part;
			part          = (uint32_t)(word / 1000000000);
			memcpy(data + i * sizeof(part), &part, sizeof(part));
			if (!part && i + 1 == count) --count;
			remainder = word % 1000000000;
		}
		size_t live = data == (unsigned char *)text ? count * sizeof(uint32_t) : 0;
		for (int i = 0; i < 9; ++i) {
			// Reserve space for rounding through a power of ten and the terminator.
			if (pos <= 2 || pos <= live) clothRtError("formatted float exceeds scratch storage");
			text[--pos] = (char)('0' + remainder % 10);
			remainder /= 10;
			if (!count && !remainder) break;
		}
	} while (count);
	memmove(text, text + pos, capacity - pos);
	return (Decimal){ text, capacity - pos, tail };
}

static Decimal decimalFloor (char *text, size_t capacity, Number x, int64_t places, int64_t precision) {
	int64_t exponent = places < 0 ? -places : places;
	for (;; precision = refine(precision)) {
		size_t      n = decimalCapacity(precision);
		uint32_t    storage[3][n];
		WordBuffers work  = { storage[0], storage[1], storage[2], n };
		bool        tail  = false;
		Number      lower = powerOfFive(work, exponent, precision, false);
		Magnitude   value = scaledFloor(work, x, places, lower, &tail);
		if (lower.scale) {
			// Preserve only the integer part while computing the other bound.
			uint32_t saved[value.count ? value.count : 1];
			if (value.count) memcpy(saved, value.words, value.count * sizeof(*saved));
			Number    upper     = powerOfFive(work, exponent, precision, true);
			bool      otherTail = false;
			Magnitude other     = scaledFloor(work, x, places, upper, &otherTail);
			if (tail != otherTail || order((Magnitude){ saved, value.count }, other) != 0) continue;
			value = other;
		}
		return decimalDigits(text, capacity, value.words, value.count, tail);
	}
}

// Fixed notation can spell out millions of integer digits. Shift the
// significand by at most 31 bits here and put the whole zero words in
// the final result itself.
static Decimal expandedInteger (Number x, char *text, size_t capacity) {
	uint32_t  high[x.significand.count + 1];
	Magnitude top   = shiftInto((Magnitude){ high, x.significand.count + 1 }, x.significand, x.scale % 32);
	size_t    zeros = (size_t)(x.scale / 32);
	if (zeros + top.count > capacity / sizeof(uint32_t)) clothRtError("formatted float exceeds addressable text");
	memset(text, 0, zeros * sizeof(uint32_t));
	memcpy(text + zeros * sizeof(uint32_t), top.words, top.count * sizeof(uint32_t));
	return decimalDigits(text, capacity, text, zeros + top.count, false);
}

static void increase (Decimal *x) {
	for (size_t i = x->count; i-- > 0;) {
		if (x->text[i] != '9') {
			++x->text[i];
			return;
		}
		x->text[i] = '0';
	}
	x->text[0] = '1';
	if (x->count) x->text[x->count] = '0';
	++x->count;
}

static int compareDigits (Decimal a, Decimal b) {
	if (a.count != b.count) return a.count < b.count ? -1 : 1;
	return memcmp(a.text, b.text, a.count);
}

static void roundDigits (Decimal *x, size_t drop) {
	if (!drop) return;
	if (drop > x->count) {
		x->count   = 1;
		x->text[0] = '0';
		return;
	}
	size_t keep = x->count - drop;
	bool   up   = x->text[keep] > '5';
	if (x->text[keep] == '5') {
		up = x->tail || (keep && (x->text[keep - 1] - '0') % 2);
		for (size_t i = keep + 1; !up && i < x->count; ++i) up = x->text[i] != '0';
	}
	x->count = keep;
	if (!keep) x->text[x->count++] = '0';
	if (up) increase(x);
}

// Bound the decimal candidates by the two exact binary midpoints.
// Below a normal power of two the previous spacing can be half as wide.
static size_t shortest (Number x, Format f, int64_t places, int64_t precision, Decimal *center, size_t capacity) {
	bool      closer    = x.scale > 1 - f.bias - f.fraction && !lowBits(x.significand, f.fraction);
	bool      inclusive = !bit(x.significand, 0);
	uint32_t  below = closer ? 1 : 2, above = 2;
	uint32_t  scaledWords[x.significand.count + 1], edgeWords[x.significand.count + 2];
	Magnitude scaled = shiftInto((Magnitude){ scaledWords, x.significand.count + 1 }, x.significand, 2);
	Magnitude edge   = { edgeWords, x.significand.count + 2 };
	char      low[capacity], high[capacity];
	Number    midpoint   = { combineInto(edge, scaled, (Magnitude){ &below, 1 }, true), x.scale - 2, false, Finite };
	Decimal   lower      = decimalFloor(low, capacity, midpoint, places, precision);
	midpoint.significand = combineInto(edge, scaled, (Magnitude){ &above, 1 }, false);
	Decimal upper        = decimalFloor(high, capacity, midpoint, places, precision);
	if (!inclusive || lower.tail) increase(&lower);
	if (!inclusive && !upper.tail) {
		size_t i = upper.count;
		while (upper.text[--i] == '0') upper.text[i] = '9';
		--upper.text[i];
		if (upper.text[0] == '0') {
			--upper.count;
			memmove(upper.text, upper.text + 1, upper.count);
		}
	}
	size_t drop = 0;
	// A shorter candidate exists iff the interval contains a multiple of ten.
	while (upper.count > 1) {
		bool carry = lower.text[lower.count - 1] != '0';
		if (carry && lower.count == upper.count && !memcmp(lower.text, upper.text, lower.count - 1)) break;
		--lower.count;
		--upper.count;
		if (carry) increase(&lower);
		++drop;
	}
	roundDigits(center, drop);
	Decimal best = compareDigits(*center, lower) < 0 ? lower : compareDigits(*center, upper) > 0 ? upper : *center;
	if (best.text != center->text) {
		memcpy(center->text, best.text, best.count);
		center->count = best.count;
	}
	return drop;
}

void clothFloatWriteDecimal (const void *value, uint32_t width, char conversion, int precision, ClothFloatWriter writer, void *context) {
	Format           f = format(width);
	uint32_t         words[wordCount(width)];
	Number           x           = unpack(words, value, f);
	const double     logTenOfTwo = 0.3010299956639812;
	int              limit       = (int)((f.fraction + 1) * logTenOfTwo) + 2;
	ClothFloatDigits result      = { NULL, 0, limit, x.negative, x.kind != Finite };
	if (result.special || zero(x)) {
		char special[4];
		strcpy(special, x.kind == NotNumber ? "nan" : x.kind == Infinity ? "inf" : "0");
		result.digits = special;
		writer.write(context, result);
		return;
	}

	// The estimate only selects guard digits. The exact digit count
	// determines the exponent, including when rounding changes it.
	int64_t estimate = (int64_t)((x.scale + length(x.significand) - 1) * logTenOfTwo);
	int64_t keep     = !conversion ? limit : conversion == 'e' ? (int64_t)precision + 1 : precision ? precision : 1;
	if (conversion == 'f') keep = estimate + precision + 2;
	if (keep < 1) keep = 1;
	if (keep > INT32_MAX / 4) clothRtError("formatted float exceeds addressable text");
	int64_t places = keep + 2 - estimate;
	// Once all binary fraction bits are represented, additional decimal
	// places are zero padding. The renderer writes them into the result.
	if (conversion && places > 0 && places > -x.scale) places = x.scale < 0 ? -x.scale : 0;
	int64_t needed = places + estimate;
	if (needed < 1) needed = 1;
	// Long integers can use the result buffer for both the binary shift
	// and the decimal expansion.
	bool expand = !places && needed > ExpandAfter;
	if (expand && !writer.reserve) clothRtError("missing decimal output storage");
	if (!expand && needed > MaxDecimalDigits) clothRtError("formatted float exceeds scratch storage");
	// Allow for the estimate's rounding, both midpoints and a decimal carry.
	size_t  capacity = (size_t)needed + 8;
	char    text[expand ? 1 : capacity];
	int64_t work   = width + 4 * needed + 64;
	Decimal digits = expand ? expandedInteger(x, writer.reserve(context, capacity), capacity) : decimalFloor(text, capacity, x, places, work);
	if (!conversion)
		places -= (int64_t)shortest(x, f, places, work, &digits, capacity);
	else {
		int64_t drop = conversion == 'f' ? places - precision : (int64_t)digits.count - keep;
		if (drop > 0) {
			roundDigits(&digits, drop > (int64_t)digits.count ? digits.count + 1 : (size_t)drop);
			places -= drop;
		}
	}
	result.order = digits.text[0] == '0' ? 0 : (int64_t)digits.count - 1 - places;
	while (digits.count > 1 && digits.text[digits.count - 1] == '0') --digits.count;
	digits.text[digits.count] = '\0';
	result.digits             = digits.text;
	writer.write(context, result);
}

// The original C interface transfers an independent, caller-owned result.
static char *reserveDecimal (void *context, size_t size) {
	ClothFloatDigits *out = context;
	out->digits           = malloc(size);
	if (!out->digits) clothRtError("unable to format float");
	return out->digits;
}

static void copyDecimal (void *context, ClothFloatDigits value) {
	ClothFloatDigits *out = context;
	if (out->digits != value.digits) {
		size_t size  = strlen(value.digits) + 1;
		value.digits = memcpy(reserveDecimal(context, size), value.digits, size);
	}
	*out = value;
}

ClothFloatDigits clothFloatDecimal (const void *value, uint32_t width, char conversion, int precision) {
	ClothFloatDigits result = { 0 };
	clothFloatWriteDecimal(value, width, conversion, precision, (ClothFloatWriter){ copyDecimal, reserveDecimal }, &result);
	return result;
}
