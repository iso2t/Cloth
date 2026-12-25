// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cloth/float.h>
#include <cloth/text.h>

#include <assert.h>
#include <stdlib.h>
#include <string.h>

size_t decimalAllocations;

static void parse (void *bits, uint32_t width, const char *text) {
	decimalAllocations = 0;
	clothFloatParse(bits, width, text);
	assert(!decimalAllocations);
}

static ClothText render (const void *bits, uint32_t width, const char *format) {
	ClothText field    = { .data = (const unsigned char *)format, .length = format ? strlen(format) : 0 };
	ClothText text     = { 0 };
	decimalAllocations = 0;
	clothRtTextFloatBits(&text, format ? &field : NULL, 0, NULL, bits, width);
	assert(decimalAllocations == 1 && text.owner);
	return text;
}

static void expect (ClothText text, const char *expected) {
	assert(text.length == strlen(expected) && !memcmp(text.data, expected, text.length));
	clothTextRelease(&text);
}

static void nested (void *context, ClothFloatDigits value) {
	assert(!decimalAllocations && !strcmp(value.digits, "125"));
	expect(render(context, 128, "%+.1E"), "+1.2E+00");
	assert(!strcmp(value.digits, "125"));
}

int main (void) {
	unsigned char bits[8192], again[8192];
	parse(bits, 128, "1.25");
	ClothText retained = render(bits, 128, NULL);
	decimalAllocations = 0;
	clothFloatWriteDecimal(bits, 128, 0, 0, (ClothFloatWriter){ .write = nested }, bits);
	decimalAllocations     = 0;
	ClothFloatDigits owned = clothFloatDecimal(bits, 128, 0, 0);
	assert(decimalAllocations == 1);
	for (int i = 0; i < 64; ++i) {
		parse(bits, 128, "0.1");
		expect(render(bits, 128, NULL), "0.1");
		expect(render(bits, 128, "%+08.2f"), "+0000.10");
		expect(render(bits, 128, "%-#8.4g"), "0.1000  ");
	}
	assert(!strcmp(owned.digits, "125"));
	free(owned.digits);
	expect(retained, "1.25");

	parse(bits, 14, "-0.0");
	expect(render(bits, 14, NULL), "-0");
	parse(bits, 14, "1e10000000");
	expect(render(bits, 14, "%+08G"), "    +INF");
	clothRtFloatBinary(again, bits, bits, 14, '-');
	expect(render(again, 14, NULL), "nan");

	// Long suffixes just above an even midpoint and just below an odd
	// midpoint cannot be rounded as if the prefix were exact.
	static char literal[200001];
	memset(literal, '0', sizeof(literal) - 1);
	memcpy(literal, "1.001953125", 11);
	literal[sizeof(literal) - 2] = '1';
	parse(bits, 14, literal);
	parse(again, 14, "1.00390625");
	assert(!memcmp(bits, again, 2));
	memset(literal, '9', sizeof(literal) - 1);
	memcpy(literal, "1.005859374", 11);
	parse(bits, 14, literal);
	assert(!memcmp(bits, again, 2));

	// Literal length and requested zero padding can exceed the word buffers.
	memset(literal, '0', sizeof(literal) - 1);
	literal[0]                   = '1';
	literal[1]                   = '.';
	literal[sizeof(literal) - 2] = '1';
	parse(bits, 128, literal);
	ClothText padded = render(bits, 128, "%.200000f");
	assert(padded.length == 200002 && !memcmp(padded.data, "1.", 2));
	for (size_t i = 2; i < padded.length; ++i) assert(padded.data[i] == '0');
	clothTextRelease(&padded);
	parse(bits, 873, "1e-10000000");
	expect(render(bits, 873, NULL), "1e-10000000");
	parse(bits, 873, "1e165000");
	ClothText expanded = render(bits, 873, "%+0165008.2f");
	assert(expanded.length == 165008 && !memcmp(expanded.data, "+000099", 7));
	assert(!memcmp(expanded.data + expanded.length - 3, ".00", 3));
	memcpy(literal, expanded.data + 5, 165000);
	literal[165000] = 0;
	clothTextRelease(&expanded);
	parse(again, 873, literal);
	assert(!memcmp(bits, again, (873 + 7) / 8));
	ClothText scientific = render(bits, 873, "%.165000e");
	assert(scientific.length == 165010 && scientific.data[0] == literal[0] && scientific.data[1] == '.');
	assert(!memcmp(scientific.data + 2, literal + 1, 164999));
	assert(!memcmp(scientific.data + scientific.length - 9, "0e+164999", 9));
	clothTextRelease(&scientific);

	ClothText field = { .data = (const unsigned char *)"%200.2f", .length = 7 };
	ClothText native;
	decimalAllocations = 0;
	clothRtFormatFloatField(&native, &field, 0, NULL, 1.25);
	assert(decimalAllocations == 1 && native.length == 200 && !memcmp(native.data + 196, "1.25", 4));
	clothTextRelease(&native);

	// The intermediate power and shifted dividend can exceed the largest
	// public integer operation. Verify every bit of the round trip.
	clothFloatLimit(bits, 65536, false);
	ClothText largest = render(bits, 65536, NULL);
	assert(largest.length < sizeof(literal));
	memcpy(literal, largest.data, largest.length);
	literal[largest.length] = 0;
	clothTextRelease(&largest);
	parse(again, 65536, literal);
	assert(!memcmp(bits, again, sizeof(bits)));
}
