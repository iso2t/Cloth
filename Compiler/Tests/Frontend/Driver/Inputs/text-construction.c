// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "../../../../Runtime/src/runtime_internal.h"
#include <cloth/text.h>

#include <assert.h>
#include <stdint.h>
#include <string.h>

size_t formatAllocations;

#define TEXT(s) (ClothText){ .data = (const unsigned char *)(s), .length = sizeof(s) - 1 }

static void check (ClothText text, ClothText expected) {
	assert(text.length == expected.length);
	if (text.length) assert(!memcmp(text.data, expected.data, text.length));
}

static void expect (ClothText *text, ClothText expected) {
	check(*text, expected);
	assert(formatAllocations == (expected.length != 0));
	assert(!!text->owner == !!expected.length);
	clothTextRelease(text);
	formatAllocations = 0;
}

static void construction (void) {
	ClothText text, joined, view;
	clothRtTextJoin(&text, NULL, 0);
	expect(&text, TEXT(""));
	const ClothText parts[] = { TEXT("a\0"), { 0 }, TEXT("é"), TEXT("😀") };
	clothRtTextJoin(&joined, parts, 4);
	assert(formatAllocations == 1 && joined.owner);
	clothRtTextSubstring(&view, &joined, 1, 3);
	formatAllocations = 0;
	clothRtTextJoin(&text, (ClothText[]){ view, joined, view }, 3);
	clothTextRelease(&joined);
	clothTextRelease(&view);
	expect(&text, TEXT("\0éa\0é😀\0é"));

	const int32_t scalars[] = { 0, 0x7f, 0x80, 0x7ff, 0x800, 0xffff, 0x10000, 0x10ffff, '!' };
	clothRtTextFromChars(&text, scalars, sizeof(scalars) / sizeof(*scalars));
	check(text, TEXT("\0\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xef\xbf\xbf\xf0\x90\x80\x80\xf4\x8f\xbf\xbf!"));
	assert(formatAllocations == 1);
	formatAllocations  = 0;
	ClothArray decoded = { 0 };
	clothRtTextChars(&decoded, &text);
	assert(formatAllocations == 1 && decoded.length == sizeof(scalars) / sizeof(*scalars));
	assert(!memcmp(decoded.data, scalars, sizeof(scalars)));
	clothRtArrayRelease(&decoded);
	clothTextRelease(&text);
	formatAllocations = 0;
	clothRtTextFromChars(&text, NULL, 0);
	expect(&text, TEXT(""));
	clothRtTextChar(&text, 0);
	expect(&text, TEXT("\0"));
}

static void writer (void) {
	ClothText target, text;
	clothRtTextReserve(&target, 0);
	clothRtTextFinish(&text, &target);
	expect(&text, TEXT(""));
	for (int pass = 0; pass < 2; ++pass) {
		size_t end = clothRtTextWriteScalar(&target, 0, 0x1f600);
		end        = clothRtTextWritePart(&target, end, &TEXT("\0é"));
		end        = clothRtTextWriteScalar(&target, end, '!');
		assert(end == 8 && !target.data && !target.length);
		if (!pass) {
			assert(!formatAllocations);
			clothRtTextReserve(&target, end);
		}
	}
	clothRtTextFinish(&text, &target);
	assert(target.owner == text.owner);
	clothTextRelease(&target);
	expect(&text, TEXT("😀\0é!"));
	// Abandoning a reservation releases its storage just like any other owner.
	clothRtTextReserve(&target, 8);
	clothTextRelease(&target);
	formatAllocations = 0;
}

static void transformedSlices (void) {
	ClothText source, prefix, suffix, target = { 0 }, text;
	clothRtTextJoin(&source, &TEXT("é\0ɑK😀"), 1);
	const size_t at = clothRtTextFind(&source, &TEXT("ɑK"), 0);
	assert(at == 2);
	const int32_t upper = clothRtCharCase(clothRtTextAt(&source, at), 1);
	const int32_t lower = clothRtCharCase(clothRtTextAt(&source, at + 1), 0);
	clothRtTextSubstring(&prefix, &source, 0, at);
	clothRtTextSubstring(&suffix, &source, at + 2, 5);
	clothTextRelease(&source);
	// The mapped scalars grow and shrink in UTF-8. Measure before reserving.
	formatAllocations = 0;
	for (int pass = 0; pass < 2; ++pass) {
		size_t end = clothRtTextWritePart(&target, 0, &prefix);
		end        = clothRtTextWriteScalar(&target, end, upper);
		end        = clothRtTextWriteScalar(&target, end, lower);
		end        = clothRtTextWritePart(&target, end, &suffix);
		if (!pass) clothRtTextReserve(&target, end);
	}
	clothTextRelease(&prefix);
	clothTextRelease(&suffix);
	clothRtTextFinish(&text, &target);
	clothTextRelease(&target);
	expect(&text, TEXT("é\0Ɑk😀"));
}

static void fields (void) {
	ClothText text;
	clothRtFormatTextField(&text, &TEXT("%-5.2s"), &TEXT("😀\0λ"));
	expect(&text, TEXT("😀\0   "));
	clothRtFormatTextField(&text, &TEXT("%4s"), &TEXT("é"));
	expect(&text, TEXT("   é"));
	clothRtFormatTextField(&text, &TEXT("%2.0s"), &TEXT("x"));
	expect(&text, TEXT("  "));
	clothRtFormatCharField(&text, &TEXT("%3c"), 1, NULL, 0x1f600);
	expect(&text, TEXT("  😀"));
	clothRtFormatCharField(&text, &TEXT("%-2c"), 1, NULL, 0);
	expect(&text, TEXT("\0 "));

	ClothText pattern;
	clothRtTextJoin(&pattern, &TEXT("α%s\0%%%%%%:%2c%%"), 1);
	formatAllocations = 0;
	ClothArray parts  = { 0 };
	clothRtFormatParts(&parts, &pattern, 2);
	// Only the result array and the two literals with escaped percents allocate.
	assert(formatAllocations == 3 && parts.length == 5);
	ClothText *items = (ClothText *)parts.data;
	assert(items[0].owner == pattern.owner && items[1].owner == pattern.owner);
	clothTextRelease(&pattern);
	check(items[0], TEXT("α"));
	check(items[1], TEXT("%s"));
	check(items[2], TEXT("\0%%%:"));
	check(items[3], TEXT("%2c"));
	check(items[4], TEXT("%"));
	for (size_t i = 0; i < parts.length; ++i) clothTextRelease(items + i);
	clothRtArrayRelease(&parts);
}

// Force the streaming path even for a seekable stream. A multibyte scalar
// straddles the first growth, then invalid bytes exercise partial cleanup.
static void stream (void) {
	FILE *file = tmpfile();
	assert(file);
	for (size_t i = 0; i < 8191; ++i) assert(fputc('a', file) != EOF);
	assert(fwrite("😀\xff", 1, 5, file) == 5);
	rewind(file);
	uint8_t   valid;
	ClothText text    = { 0 };
	formatAllocations = 0;
	assert(clothReadText(file, 8195, 0, &text, &valid) && valid);
	assert(formatAllocations == 2 && text.length == 8195 && !memcmp(text.data + 8191, "😀", 4));
	clothTextRelease(&text);
	assert(clothReadText(file, SIZE_MAX, 0, &text, &valid) && !valid && !text.owner);
	rewind(file);
	formatAllocations = 0;
	assert(clothReadText(file, 8191, 8191, &text, &valid) && valid && formatAllocations == 1);
	clothTextRelease(&text);
	assert(!fclose(file));
}

static void lines (void) {
	ClothText text, saved;
	formatAllocations = 0;
	assert(clothRtTextInput(&saved, &TEXT("")) && formatAllocations == 1);
	formatAllocations = 0;
	for (int i = 0; i < 2; ++i) {
		assert(clothRtTextInput(&text, &TEXT("")));
		expect(&text, TEXT(""));
	}
	assert(clothRtTextInput(&text, &TEXT("")) && text.length == 67);
	assert(formatAllocations <= 2 && !memcmp(text.data + 63, "😀", 4));
	clothTextRelease(&text);
	assert(!clothRtTextInput(&text, &TEXT("")));
	formatAllocations = 0;
	assert(clothRtTextInput(&text, &TEXT("")));
	expect(&text, TEXT("last\r"));
	assert(!clothRtTextInput(&text, &TEXT("")) && !formatAllocations);
	check(saved, TEXT("first\0line"));
	clothTextRelease(&saved);
}

int main (int argc, char **argv) {
	if (argc > 1) {
		ClothText out, huge = { .length = PTRDIFF_MAX / 2 };
		if (!strcmp(argv[1], "join"))
			clothRtTextJoin(&out, (ClothText[]){ huge, huge }, 2);
		else if (!strcmp(argv[1], "measure")) {
			const ClothText target = { 0 };
			const size_t    end    = clothRtTextWritePart(&target, 0, &huge);
			clothRtTextWritePart(&target, end, &huge);
		} else if (!strcmp(argv[1], "reserve"))
			clothRtTextReserve(&out, SIZE_MAX);
		else if (!strcmp(argv[1], "immutable"))
			clothRtTextWriteScalar(&TEXT("abc"), 0, 'X');
		else if (!strcmp(argv[1], "scalar"))
			clothRtTextWriteScalar(&TEXT(""), 0, 0xd800);
		else {
			ClothText target;
			clothRtTextReserve(&target, 1);
			if (!strcmp(argv[1], "partial")) clothRtTextFinish(&out, &target);
			if (!strcmp(argv[1], "offset")) clothRtTextWritePart(&target, 1, &TEXT(""));
			if (!strcmp(argv[1], "capacity")) clothRtTextWriteScalar(&target, 0, 0x1f600);
			ClothText copy = clothTextRetain(target);
			clothRtTextWriteScalar(&target, 0, '!');
			clothRtTextFinish(&out, &target);
			clothRtTextWriteScalar(&copy, 0, '?');
		}
		return 2;
	}
	construction();
	writer();
	transformedSlices();
	fields();
	stream();
	lines();
}
