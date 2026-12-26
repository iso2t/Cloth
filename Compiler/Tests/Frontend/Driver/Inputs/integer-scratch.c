// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/text.h>

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

size_t formatAllocations;

static ClothText convert (const unsigned char *bits, uint32_t width, bool sign, int radix) {
	ClothText result;
	formatAllocations = 0;
	clothRtTextInteger(&result, bits, width, sign, radix);
	assert(formatAllocations == 1 && result.owner);
	return result;
}

static ClothText field (const unsigned char *bits, uint32_t width, bool sign, const char *format) {
	const ClothText spec = { .data = (const unsigned char *)format, .length = strlen(format) };
	ClothText       result;
	formatAllocations = 0;
	clothRtFormatIntegerField(&result, &spec, 1, NULL, bits, width, sign);
	assert(formatAllocations == (result.length != 0) && !!result.owner == !!result.length);
	return result;
}

static void expect (ClothText text, const char *expected) {
	assert(text.length == strlen(expected));
	if (text.length) assert(!memcmp(text.data, expected, text.length));
	clothTextRelease(&text);
}

int main (void) {
	// Keep a result across calls and ignore nonzero padding above bit 64.
	unsigned char bits[8192] = { 42 };
	ClothText     retained   = convert(bits, 128, true, 10);
	memset(bits, 0xff, 8);
	bits[8] = 0xfe;
	for (int radix = 2; radix <= 36; ++radix) {
		ClothText text  = convert(bits, 65, true, radix);
		uint64_t  value = UINT64_MAX;
		for (size_t i = text.length; i; --i) {
			assert(value && text.data[i - 1] == "0123456789abcdefghijklmnopqrstuvwxyz"[value % radix]);
			value /= radix;
		}
		assert(!value);
		clothTextRelease(&text);
	}
	assert(bits[8] == 0xfe);
	expect(convert(bits, 1, true, 2), "-1");
	expect(convert(bits, 1, false, 36), "1");

	const unsigned char positive[] = { 42 }, negative[] = { 0xd6, 1 }, zero[] = { 0 };
	expect(field(positive, 8, true, "%#08X"), "0X00002A");
	expect(field(positive, 8, false, "%-#8.4x"), "0x002a  ");
	expect(field(positive, 8, false, "% #o"), " 052");
	expect(field(negative, 9, true, "%+#010b"), "-0b0101010");
	expect(field(negative, 9, true, "%+08.4i"), "   -0042");
	expect(field(zero, 1, false, "%.0u"), "");
	expect(field(zero, 1, true, "%+.0d"), "+");
	expect(field(zero, 1, false, "%#.0o"), "0");
	expect(field(zero, 1, false, "%#05x"), "00000");

	// Width and precision can both exceed the largest scratch buffer.
	ClothText padded = field(positive, 8, false, "%+200003.200000u");
	assert(padded.length == 200003 && !memcmp(padded.data, "  +", 3));
	for (size_t i = 3; i < padded.length - 2; ++i) assert(padded.data[i] == '0');
	assert(!memcmp(padded.data + padded.length - 2, "42", 2));
	clothTextRelease(&padded);

	memset(bits, 0xff, sizeof(bits));
	ClothText largest = convert(bits, 65536, false, 10);
	assert(largest.length == 19729 && !memcmp(largest.data, "20035299304068464649", 20));
	assert(!memcmp(largest.data + largest.length - 20, "45587895905719156735", 20));
	clothTextRelease(&largest);
	memset(bits, 0, sizeof(bits));
	bits[sizeof(bits) - 1] = 0x80;
	ClothText minimum      = convert(bits, 65536, true, 2);
	assert(minimum.length == 65537 && !memcmp(minimum.data, "-1", 2));
	for (size_t i = 2; i < minimum.length; ++i) assert(minimum.data[i] == '0');
	clothTextRelease(&minimum);
	expect(retained, "42");
}
